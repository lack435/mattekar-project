#include "AcTeleportGate.h"
#include "AcPortalRig.h"
#include "AcCameraDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcBiomeDressingDomain.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDistanceFieldRebuild.h"
#include "AcFarTerrainDomain.h"
#include "AcAudioDomain.h"
#include "AcBridgeReader.h"
#include "AcLobbyDomain.h"
#include "AcLegacyViewDomain.h"
#include "AcUiZBands.h"
#include "AcWorldStreamer.h"
#include "AcObjectMirror.h"
#include "AcAssetLibrary.h"
#include "AcFrameContext.h"
#include "AcBridgeLog.h"
#include "AcTeleportGateInternal.h"
#include "AcHoldAssetPacer.h"
#include "AcHoldPacing.h"
#include "AcNativePresentationAudit.h"
#include "AcNativeSessionTypes.h"

#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeExit.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/Actor.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/PostProcessComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "PipelineStateCache.h"
#include "Camera/PlayerCameraManager.h"
#include "UnrealClient.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Styling/SlateBrush.h"
#include "Styling/CoreStyle.h"

// Exit-sync instrumentation (ADR 0012 P2): the bridge's portal_trace.log stamps its edges with the Win32
// GetTickCount, so UE must sample the SAME clock for the two logs to be diffable. FPlatformTime is QPC-
// based and would not line up. Windows-only, like the rest of the mirror (it shadows a Win32 client).
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

#if WITH_EDITOR
#include "Editor.h"
#endif
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
	// UE-side backstop: reveal even if the transition never resolves, so a stall can't leave
	// the screen black. The bridge's fail-safe is 30 s from ACK, and ACK can trail the early
	// teleport hook by ~7 s, so keep this above that combined envelope. Normally readiness
	// releases AC_TP_ACTIVE first and this never fires.
	constexpr double kMaxHoldSeconds = 40.0;
	// Login has no PlayerTeleport message. The bridge now begins its hold on acclient's entry portal
	// space (creature_mode rising), live-measured ~1.8 s after the first in-world frame, but its safety
	// net still begins only at the client's local load-complete ACK, ~7.5 s after it. Keep the entry
	// portal through that whole window so a late AC_TP_ACTIVE joins the SAME hold on either path instead
	// of starting a second collapse; this grace only decides when an entry with NO bridge hold at all
	// gives up waiting for one.
	constexpr double kWorldEntryBridgeGraceSeconds = 8.0;
	// A sampled downturn after any substantial peak is the source cut. Requiring a near-perfect 0.95
	// sample made the cut depend on landing inside a ~100 ms window during the busiest load phase.
	constexpr float kClientWarpPeakThreshold = 0.5f;
	constexpr float  kRevealSeconds = 0.65f;     // P1 fallback black-fade duration (no portal assets)
	// Min-duration floor (ADR 0012 P3): a light/cached destination streams in ~15 ms
	// (live-measured), which would flash the portal-space hold for a single frame instead of
	// reading as a transition. Withhold ue_ready until at least this long has elapsed since the
	// hold began -- the bridge keeps the ack (and the server keeps the player in portal-space,
	// hidden and unable to act) for the whole floor, so it is a real protected transition, not a
	// flicker. Well under the bridge's 30 s fail-safe, so a genuinely slow load is unaffected
	// (it publishes as soon as it is realized, which is already past the floor).
	//
	// In practice this floor -- not streaming -- often establishes the earliest destination-ready time. The
	// visual still remains in the moving tunnel until native exit intent arrives, then runs its fixed arc;
	// the floor also bounds how early a stale bridge can enter that fixed fallback exit.
	constexpr double kMinHoldSeconds = 1.5;
	// A normal warm recall reached destination readiness at +1.5 s and native collapse intent at about
	// +4.7 s. Four seconds lets that measured edge win by about 0.8 s while bounding stale/missed intent
	// about five seconds inside the ACK-relative fail-safe in the 26 s cold-load case.
	constexpr double kMissingExitIntentGraceSeconds = 4.0;
	// RequestFastHold (a survey tool's teleport): the request is sent just before the teleport command, so
	// the hold it is for begins within a server round trip; past this a hold is somebody else's.
	constexpr double kFastHoldRequestSeconds = 10.0;
	// The client places the player within a server round trip of the teleport; a fast hold whose player is not
	// at the target by then (the client refused the point, or the server sent them elsewhere) becomes an
	// ordinary hold rather than waiting out the bridge's fail-safe behind a black screen.
	constexpr double kFastHoldConfirmSeconds = 3.0;
	// A fast hold's cover lifts quickly: the point is to see the destination, not to dress the arrival.
	constexpr float kFastRevealSeconds = 0.15f;

	bool ShouldSynthesizeInboundExit(bool bWorldExitHold, bool bDestinationReady, bool bSawActive,
		bool bInboundExitRequested, bool bIntentGraceElapsed)
	{
		return !bWorldExitHold && bDestinationReady && bSawActive && !bInboundExitRequested
			&& bIntentGraceElapsed;
	}

	static TAutoConsoleVariable<int32> CVarPortalDebugHold(TEXT("ac.Portal.DebugHold"), 0,
		TEXT("DEV: 1=spawn+hold the portal visual statically (no teleport needed) for live tuning of "
		     "the other ac.Portal.* params; 0=normal teleport-driven behavior."));
	static TAutoConsoleVariable<float> CVarPortalDebugWarp(TEXT("ac.Portal.DebugWarp"), 0.0f,
		TEXT("DEV: static 0..1 radial warp while DebugHold is enabled."));
	static TAutoConsoleVariable<int32> CVarPortalDebugBlockDestinationReady(
		TEXT("ac.Portal.DebugBlockDestinationReady"), 0,
		TEXT("DEV certification only: 1 keeps UE destination readiness false so client-first and "
			 "bridge fail-safe paths can be exercised; 0 is production behavior."));
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalIntentFallbackTest,
	"Mattekar.Streaming.Portal.IntentFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalIntentFallbackTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Missing intent is synthesized after the ready grace"),
		ShouldSynthesizeInboundExit(false, true, true, false, true));
	TestFalse(TEXT("Fallback waits through the bounded intent grace"),
		ShouldSynthesizeInboundExit(false, true, true, false, false));
	TestFalse(TEXT("Fallback waits for the bridge active baseline"),
		ShouldSynthesizeInboundExit(false, true, false, false, true));
	TestFalse(TEXT("Fallback cannot bypass destination readiness"),
		ShouldSynthesizeInboundExit(false, false, true, false, true));
	TestFalse(TEXT("Fallback cannot manufacture a logout exit"),
		ShouldSynthesizeInboundExit(true, true, true, false, true));
	return true;
}
#endif

namespace AcTeleportGatePrivate
{
	unsigned long AcTraceTick() { return ::GetTickCount(); }

	APlayerCameraManager* CameraManager(UWorld* World)
	{
		return World ? UGameplayStatics::GetPlayerCameraManager(World, 0) : nullptr;
	}
}

void UAcTeleportGate::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	FarTerrain = Owner.GetDomain<UAcFarTerrainDomain>();
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	BiomeDressing = Owner.GetDomain<UAcBiomeDressingDomain>();
	Characters = Owner.GetDomain<UAcCharacterPresentationDomain>();
	AssetPacer = MakeShared<FAcHoldAssetPacer>();
}

void UAcTeleportGate::Deinitialize()
{
	// (No UnlockFOV: this domain no longer locks the camera FOV at all -- the exit is a screen-space
	// remap. Calling it unconditionally would clear a lock some OTHER system owns.)
	DespawnPortal();
	AcDistanceFieldRebuild::Shutdown(); // a rebuild still waiting is for this world
	bWorldWasHidden = false;
	AssetPacer.Reset();
	CachedTickTeleport.Reset();
	Subsystem = nullptr;
	Streamer = nullptr;
	FarTerrain = nullptr;
	Mirror = nullptr;
	Assets = nullptr;
	BiomeDressing = nullptr;
	Characters = nullptr;
}

void UAcTeleportGate::ResetState()
{
	bHolding = false;
	bReadySent = false;
	bDestinationReady = false;
	bWorldEntryHold = false;
	LastNativeWorldEntryEpoch = 0;
	bWorldExitHold = false;
	bSawActive = false;
	DestLandblock = 0;
	DestCellId = 0;
	bDestIndoors = false;
	CoveringHoldTicks = 0;
	InvalidateTickTeleportCache();
	bSeqInit = false;
	LastHibernatedAckCellId = 0;
	bHaveLastLandblock = false;
	bPortalActive = false;
	bPortalReplacementPending = false;
	bRevealing = false;
	bDebugWarpActive = false;
	bSawClientExited = false;
	bClientWarpValid = false;
	ClientWarp = 0.0f;
	bClientModeValid = false;
	bClientInPortalSpace = false;
	bSawClientWarp = false;
	bInboundExitRequested = false;
	MaxClientWarp = 0.0f;
	bWorldExitPortalPhase = false;
	bWorldExitConfirmed = false;
	NativeWorldExitEpoch = 0;
	WorldExitPortalStartSeconds = 0.0;
	bInboundExitPlaying = false;
	AcCameraArrival::Clear(Subsystem ? Subsystem->GetWorld() : nullptr); // this world's queued landing pulse dies with the cancelled arrival
	bVisualCompleteAwaitingRelease = false;
	InboundExitStartSeconds = 0.0;
	bExitCueDispatched = false;
	DestinationReadyStartSeconds = 0.0;
	ResetTunnelPerf(0.0);
	bWarpStateInit = false;
	EndSceneHandOver();
	bFastHold = false;
	FastCell = 0;
	FastStartCell = 0;
	bFastRequestPending = false;
	LastPlayerCell = 0;
	bPlayerCellFresh = false;
	bFastTeleportLive = false;
	bFastPortalKnown = false; // a new connection may be a new section: write the level again
}

bool UAcTeleportGate::IsFastDestinationConfirmed() const
{
	const uint32 Landblock = FastCell >> 16;
	// Landblock alone is not enough: the early hold begin publishes the pre-teleport cell, and a stop in the
	// same landblock would match it before the player moved. Leaving the start cell (or standing in the target,
	// for a stop that revisits where the player stands) is what says the teleport happened. With no start cell
	// (0, unread) only the target cell itself does; a placement elsewhere then falls back after the confirm time.
	const bool bLeftStart = FastStartCell != 0 && LastPlayerCell != FastStartCell;
	// Only this frame's observation counts: a cached cell from a frame that no longer reads proves nothing.
	return DestLandblock == Landblock && bPlayerCellFresh && LastLandblock == Landblock
		&& (bLeftStart || LastPlayerCell == FastCell);
}

void UAcTeleportGate::PublishFastPortal(bool bHaveTeleport, const FAcTeleportState& Teleport, double Now)
{
	// The bridge has let the fast teleport go (it replayed the client's ack), or it never will: done.
	if (bFastTeleportLive && ((bHaveTeleport && bSawActive && !Teleport.bActive)
		|| Now - HoldStartSeconds > kMaxHoldSeconds))
	{
		bFastTeleportLive = false;
	}
	// Up from the request, so the client's timers are cut from the teleport's first frame: the bridge
	// applies it only while it holds a teleport, which a stale request cannot outlast by much.
	const bool bRequestPending = bFastRequestPending && Now - FastRequestSeconds <= kFastHoldRequestSeconds;
	const bool bWant = bRequestPending || bFastTeleportLive;
	if ((!bFastPortalKnown || bWant != bFastPortalPublished) && Subsystem->SetFastPortal(bWant))
	{
		bFastPortalPublished = bWant;
		bFastPortalKnown = true;
	}
}

void UAcTeleportGate::RequestFastHold(uint32 DestinationCellId, uint32 StartCellId)
{
	if (bHolding && bFastHold && !bRevealing)
	{
		// The next stop was sent before this one showed: the running hold now waits for the new target (the
		// bridge's refined destination follows the new teleport into the same hold).
		FastCell = DestinationCellId;
		FastStartCell = StartCellId;
		FastSinceSeconds = FPlatformTime::Seconds();
		bReadySent = false;
		bDestinationReady = false;
		bFastRequestPending = false;
		return;
	}
	bFastRequestPending = true;
	FastRequestCell = DestinationCellId;
	FastRequestStartCell = StartCellId;
	FastRequestSeconds = FPlatformTime::Seconds();
}

void UAcTeleportGate::ResetTunnelPerf(double StartSeconds)
{
	TunnelFrameCount = 0;
	TunnelFramesBelow30 = 0;
	TunnelFramesBelow45 = 0;
	TunnelFrameSeconds = 0.0;
	TunnelWorstFrameSeconds = 0.0;
	TunnelWorldFrames = 0;
	TunnelWorldFrameSeconds = 0.0;
	const FPSORuntimeCreationStats Pso = PipelineStateCache::GetPSORuntimeCreationStats();
	TunnelPsoHitchesAtStart = Pso.GraphicsPSOHitches + Pso.ComputePSOHitches;
	TunnelPerfStartSeconds = StartSeconds;
	TunnelWallSeconds = 0.0;
	bTunnelPerfFrozen = false;
	bTunnelPerfLogged = false;
}

void UAcTeleportGate::LogTunnelPerf(double NowSeconds, const TCHAR* Reason)
{
	if (bTunnelPerfLogged || bWorldExitHold || TunnelFrameCount == 0)
	{
		return;
	}
	const double WallSeconds = bTunnelPerfFrozen
		? TunnelWallSeconds
		: FMath::Max(0.0, NowSeconds - TunnelPerfStartSeconds);
	const double AverageFps = TunnelFrameSeconds > 0.0
		? double(TunnelFrameCount) / TunnelFrameSeconds : 0.0;
	const double WorstFps = TunnelWorstFrameSeconds > 0.0
		? 1.0 / TunnelWorstFrameSeconds : 0.0;
	const FPSORuntimeCreationStats Pso = PipelineStateCache::GetPSORuntimeCreationStats();
	const uint32 PsoHitches = Pso.GraphicsPSOHitches + Pso.ComputePSOHitches;
	UE_LOG(LogAcTeleport, Log,
		TEXT("[teleport-perf] dest=0x%04X reason=%s wall_ms=%.1f sampled_ms=%.1f sampled_frames=%u avg_fps=%.1f worst_fps=%.1f below30=%u below45=%u world_frames=%u world_ms=%.1f pso_hitches=%u"),
		DestLandblock, Reason, WallSeconds * 1000.0, TunnelFrameSeconds * 1000.0,
		TunnelFrameCount, AverageFps, WorstFps, TunnelFramesBelow30, TunnelFramesBelow45,
		TunnelWorldFrames, TunnelWorldFrameSeconds * 1000.0, PsoHitches - TunnelPsoHitchesAtStart);
	bTunnelPerfLogged = true;
}

void UAcTeleportGate::StartHoldFade(UWorld* World)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	// When a replacement may still mount, keep the fallback on the same removable Slate surface.
	if (Viewport && (bPortalReplacementPending || (Legacy && Legacy->IsSceneEmulationActive())))
	{
		if (!PortalWidget.IsValid())
		{
			PortalWidget = SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(FLinearColor::Black)
				.Visibility(EVisibility::HitTestInvisible);
			Viewport->AddViewportWidgetContent(PortalWidget.ToSharedRef(), AcUiZBands::TeleportPortal);
			PortalViewport = Viewport;
		}
		return;
	}
	if (APlayerCameraManager* Cm = AcTeleportGatePrivate::CameraManager(World))
	{
		// Instant, held black. Re-asserted each tick while holding (other systems may touch fade).
		Cm->SetManualCameraFade(1.0f, FLinearColor::Black, /*bFadeAudio*/ false);
	}
}

void UAcTeleportGate::RevealFade(UWorld* World)
{
	if (!PortalRig.IsValid() && PortalWidget.IsValid())
	{
		DespawnPortal();
	}
	if (APlayerCameraManager* Cm = AcTeleportGatePrivate::CameraManager(World))
	{
		Cm->StartCameraFade(1.0f, 0.0f, bFastHold ? kFastRevealSeconds : kRevealSeconds, FLinearColor::Black,
			/*bFadeAudio*/ false, /*bHoldWhenFinished*/ false);
	}
}

void UAcTeleportGate::DispatchTeleportExitCueOnce()
{
	// The exit cue leads the visible collapse (issue #1496). The fixed cosmetic exit calls this at
	// collapse-start; the stale-timed / black-fade / world-entry release paths call it as their reveal
	// begins. The latch keeps it to one dispatch per transition, so a fixed exit does not fire it again
	// when the release path runs after the portal has already dropped.
	if (bExitCueDispatched || Subsystem == nullptr)
	{
		return;
	}
	if (UAcAudioDomain* Audio = Subsystem->GetDomain<UAcAudioDomain>())
	{
		// Latch only on a real dispatch: PlayInterfaceSound returns false when the cue is rejected or
		// dropped (audio ownership not yet armed, deferred-queue full, policy/device cull), and latching
		// on that failure would suppress the release-path retry and silence the cue for the transition.
		bExitCueDispatched = Audio->PlayInterfaceSound(EAcInterfaceSoundCue::TeleportExit);
	}
}

double UAcTeleportGate::GetHoldBudgetScale() const
{
	return bHolding ? AcHoldPacing::GetBudgetScale() : 1.0;
}

void UAcTeleportGate::StopPacingAssets()
{
	if (AssetPacer)
	{
		AssetPacer->Tick(false, 1.0);
	}
}

void UAcTeleportGate::ClearDeparturesOnceVisible()
{
	if ((!HidesWorld() || IsOpeningOntoRoster()) && !HidesWorldLeft())
	{
		if (Streamer) { Streamer->RetireWaitingDepartures(); }
		if (BiomeDressing) { BiomeDressing->FlushDepartedBlocks(); }
		if (Mirror) { Mirror->FlushDeferredDespawns(); }
	}
}

void UAcTeleportGate::FinishGroundOnceVisible(UWorld& World)
{
	if (FarTerrain && !HidesWorld()) { FarTerrain->FinishSeamTiles(World); }
}

void UAcTeleportGate::RebuildDistanceFieldOnceVisible()
{
	const bool bHidden = HidesWorld();
	if (bWorldWasHidden && !bHidden)
	{
		AcDistanceFieldRebuild::RequestForArrival();
	}
	bWorldWasHidden = bHidden;
}

FAcTeleportHoldStartEvaluation UAcTeleportGate::EvaluateHoldStart(const FAcFrameContextV2& Ctx, bool bHaveT,
	const FAcTeleportState& T, double NowSeconds) const
{
	FAcTeleportHoldStartEvaluation Eval;
	if (Ctx.World == nullptr || Subsystem == nullptr || CVarPortalDebugHold.GetValueOnGameThread() != 0 ||
		Subsystem->IsWorldPresentationHibernated())
	{
		return Eval;
	}
	Eval.bValid = true;
	Eval.bHaveTeleport = bHaveT;
	if (!bHaveT)
	{
		return Eval;
	}
	const bool bOutOfWorldEntry = Ctx.bInWorld && bObservedOutOfWorld;
	Eval.bWorldEntry = T.NativeEpoch
		? (Ctx.bInWorld && T.NativeEpoch != LastNativeWorldEntryEpoch)
		: bOutOfWorldEntry;
	const uint32 EffectiveLastSeq = bSeqInit
		? LastTeleportSeq
		: (T.NativeEpoch && T.bActive ? T.TeleportSeq - 1u : T.TeleportSeq);
	Eval.bNewActive = T.bActive && (T.TeleportSeq != EffectiveLastSeq);
	Eval.bClientWarpStarted = bWarpStateInit && !bClientWarpValid && T.bClientWarpValid;
	if (Ctx.bInWorld && Ctx.PresentationFrame().bHavePlayerLandblock && bHaveLastLandblock &&
		Ctx.PresentationFrame().PlayerLandblock != LastLandblock)
	{
		const int32 Dx = int32((Ctx.PresentationFrame().PlayerLandblock >> 8) & 0xFF) - int32((LastLandblock >> 8) & 0xFF);
		const int32 Dy = int32(Ctx.PresentationFrame().PlayerLandblock & 0xFF) - int32(LastLandblock & 0xFF);
		Eval.bJump = FMath::Abs(Dx) > 1 || FMath::Abs(Dy) > 1;
	}
	Eval.bWorldExitWarp = Ctx.bInWorld && !bHolding && !Eval.bWorldEntry
		&& !T.bActive && (Eval.bClientWarpStarted || T.bNativeLogoffRequested);
	Eval.bWillBeginHold = T.NativeEpoch
		? (Eval.bNewActive || Eval.bWorldEntry || Eval.bWorldExitWarp)
		: ((!bHolding || bRevealing || bInboundExitPlaying || bVisualCompleteAwaitingRelease)
			&& (Eval.bJump || Eval.bNewActive || Eval.bWorldEntry || Eval.bWorldExitWarp));
	Eval.bWillBeFastHold = bFastRequestPending && !Eval.bWorldEntry && !Eval.bWorldExitWarp
		&& (NowSeconds - FastRequestSeconds <= kFastHoldRequestSeconds);
	// World exit plays the live outbound warp before portal space covers it; fast holds can release on Tick 0.
	Eval.bWillCoverWorld = Eval.bWillBeginHold && !Eval.bWorldExitWarp && !Eval.bWillBeFastHold;
	return Eval;
}

struct FAcCachedTickTeleport
{
	uint64 FrameCounter = MAX_uint64;
	const UWorld* World = nullptr;
	bool bValid = false;
	bool bHaveTeleport = false;
	FAcTeleportState State{};
	double EvalNow = 0.0;
	FAcTeleportHoldStartEvaluation Evaluation{};
};

void UAcTeleportGate::InvalidateTickTeleportCache() const
{
	if (CachedTickTeleport)
	{
		CachedTickTeleport->bValid = false;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcTeleportGate::SeedTickTeleportCacheForTest(const UWorld* World, bool bHaveTeleport,
	const FAcTeleportState& State, double EvalNow, const FAcTeleportHoldStartEvaluation& Eval) const
{
	if (!CachedTickTeleport)
	{
		CachedTickTeleport = MakeShared<FAcCachedTickTeleport>();
	}
	CachedTickTeleport->FrameCounter = GFrameCounter;
	CachedTickTeleport->World = World;
	CachedTickTeleport->bHaveTeleport = bHaveTeleport;
	CachedTickTeleport->State = State;
	CachedTickTeleport->EvalNow = EvalNow;
	CachedTickTeleport->Evaluation = Eval;
	CachedTickTeleport->bValid = true;
}
#endif

const FAcCachedTickTeleport& UAcTeleportGate::GetOrEvaluateTickTeleport(const FAcFrameContextV2& Ctx) const
{
	if (!CachedTickTeleport)
	{
		CachedTickTeleport = MakeShared<FAcCachedTickTeleport>();
	}
	if (CachedTickTeleport->bValid && CachedTickTeleport->FrameCounter == GFrameCounter &&
		CachedTickTeleport->World == Ctx.World)
	{
		return *CachedTickTeleport;
	}
	CachedTickTeleport->FrameCounter = GFrameCounter;
	CachedTickTeleport->World = Ctx.World;
	CachedTickTeleport->State = FAcTeleportState{};
	CachedTickTeleport->EvalNow = FPlatformTime::Seconds();
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	CachedTickTeleport->bHaveTeleport = Reader != nullptr && Reader->ReadTeleport(CachedTickTeleport->State);
	CachedTickTeleport->Evaluation = EvaluateHoldStart(
		Ctx, CachedTickTeleport->bHaveTeleport, CachedTickTeleport->State, CachedTickTeleport->EvalNow);
	CachedTickTeleport->bValid = true;
	return *CachedTickTeleport;
}

FAcTeleportHoldStartEvaluation UAcTeleportGate::EvaluateHoldStart(const FAcFrameContextV2& Ctx) const
{
	if (Ctx.World == nullptr || Subsystem == nullptr || CVarPortalDebugHold.GetValueOnGameThread() != 0 ||
		Subsystem->IsWorldPresentationHibernated())
	{
		return FAcTeleportHoldStartEvaluation{};
	}
	return GetOrEvaluateTickTeleport(Ctx).Evaluation;
}

void UAcTeleportGate::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	UWorld* World = Ctx.World;
	if (World == nullptr || Subsystem == nullptr)
	{
		StopPacingAssets();
		InvalidateTickTeleportCache();
		return;
	}
	TickHudShare(Ctx.bInWorld, Dt);
	ON_SCOPE_EXIT
	{
		ClearDeparturesOnceVisible();
		FinishGroundOnceVisible(*World);
		RebuildDistanceFieldOnceVisible();
		CoveringHoldTicks = HidesWorld() ? CoveringHoldTicks + 1u : 0u;
		InvalidateTickTeleportCache();
		if (!bHolding)
		{
			ArrivalGrounds.Reset();
		}
	};
	// The world's assets load through this slice, not the engine's own: it spreads their uploads, over a hold's
	// frames (#9364), where it also grows with a Frame Rate Limit's (#4480), and over those of play.
	const bool bPlaying = Ctx.bInWorld && !Ctx.bCharacterScene && FAcHoldAssetPacer::PacesPlay();
	AssetPacer->Tick(bHolding || bPlaying, GetHoldBudgetScale(), !bHolding);

	bool bWorldEntry = false;
	TrackOutOfWorldFrames(Ctx, bWorldEntry);

	bool bDebugHoldHandled = false;
	TickDebugHold(World, bDebugHoldHandled);
	if (bDebugHoldHandled)
	{
		return;
	}

	const FAcCachedTickTeleport& TickTeleport = GetOrEvaluateTickTeleport(Ctx);
	const FAcTeleportState T = TickTeleport.State;
	const bool bHaveT = TickTeleport.bHaveTeleport;
	const double EvalNow = TickTeleport.EvalNow;
	const FAcTeleportHoldStartEvaluation HoldEval = TickTeleport.Evaluation;
	bool bClientWarpStarted = false;
	// Mirror acclient's live exit arc BEFORE the lapped-read bail: it drives the warp every frame, and a
	// lapped tick must leave the LAST good value in place rather than reset it. Dropping to 0 for one frame
	// would snap the distortion out and back -- far worse than repeating a value for ~16 ms.
	if (bHaveT)
	{
		MirrorClientWarp(T, bClientWarpStarted);
	}
	TrackWorldExit(Ctx, T);
	PublishFastPortal(bHaveT, T, EvalNow);

	if (Subsystem->IsWorldPresentationHibernated())
	{
		bool bIgnoredJump = false;
		TrackPlayerLandblock(Ctx, bIgnoredJump);
		TickHibernatedTeleport(Ctx, bHaveT, T);
		return;
	}

	// A lapped read leaves T default (inactive). Keep the current hold if we can't read this
	// tick rather than flapping the fade; only act on a confirmed read.
	if (!bHaveT)
	{
		// Visual timing is independent of the channel read: a lapped read must not flash a reveal
		// back to fully opaque or prevent its teardown from completing.
		AdvancePortalVisual(World);
		return;
	}

	if (!bSeqInit)
	{
		LastTeleportSeq = T.NativeEpoch && T.bActive ? T.TeleportSeq - 1u : T.TeleportSeq;
		bSeqInit = true;
	}
	bool bJump = false;
	TrackPlayerLandblock(Ctx, bJump);

	if (Ctx.bInWorld && bHolding && bWorldExitHold && T.bActive)
	{
		// A real bridge hold supersedes the tentative idle-warp/logout classification. Keep the existing
		// visual cover, but hand ownership to the normal destination-readiness + ACK path so consuming this
		// teleport_seq cannot strand the bridge until its fail-safe.
		bWorldExitHold = false;
		bWorldExitPortalPhase = false;
		bSawClientWarp = false;
		bSawActive = true;
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] bridge hold superseded tentative world-exit hold"));
	}

	// A new teleport begins (or re-arms) a hold using the shared EvaluateHoldStart predicate (#9947).
	if (HoldEval.bWillBeginHold)
	{
		BeginTransitionHold(World, Ctx, T, HoldEval.bJump, HoldEval.bNewActive, HoldEval.bWorldEntry,
			HoldEval.bWorldExitWarp, HoldEval.bClientWarpStarted, HoldEval.bWillBeFastHold);
	}

	// Consume the active edge once we have seen it (so we don't re-trigger on the same hold).
	if (T.bActive)
	{
		LastTeleportSeq = T.TeleportSeq;
	}

	if (!bHolding)
	{
		return;
	}
	if (bWorldExitHold)
	{
		AdvancePortalVisual(World);
		return;
	}

	const bool bNativeEntryWithoutTeleport = T.NativeEpoch && bWorldEntryHold && !bSawActive && !T.bActive;
	const uint32 PlayerCellId = Ctx.PresentationFrame().PlayerCellId;
	RefineDestination(T, bNativeEntryWithoutTeleport ? PlayerCellId : 0u);

	const double Now = FPlatformTime::Seconds();
	bool bAssetsReady = false;
	const UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
	const uint32 NativeDestination = bNativeEntryWithoutTeleport ? DestCellId : T.DestCellId;
	const bool bNativeArrived = !T.NativeEpoch ||
		(NativeDestination && NativeDestination == PlayerCellId &&
			(!Legacy || !Legacy->IsSceneEmulationActive() || Legacy->GetEmulatedPortalDestination()));
	UpdateDestinationReadiness(Now, bNativeArrived, bAssetsReady);
	const bool bClientExitedEdge = T.bClientExited && !bSawClientExited;
	SampleTunnelFrame(Dt);
	UpdateExitIntent(T, Now, bClientWarpStarted, bClientExitedEdge, bAssetsReady);

	if (AdvancePortalVisual(World))
	{
		return;
	}
	if (bRevealing)
	{
		return; // don't re-publish ready or re-trigger release while fading the Slate image out
	}

	PublishDestinationReadyIfAllowed(T);

	TickHoldRelease(World, T, bClientExitedEdge);
}

void UAcTeleportGate::TrackOutOfWorldFrames(const FAcFrameContextV2& Ctx, bool& bOutWorldEntry)
{
	// A real character-select/loading -> in-world edge is an entry transition even though acclient sends
	// no 0xF751 PlayerTeleport message for login. Preserve the out-of-world observation across the
	// subsystem's subsequent OnBridgeLost teardown; a fresh UE attach to an already-in-world client has
	// never observed that edge and therefore does not show a phantom portal.
	if (!Ctx.bInWorld)
	{
		// Login briefly flaps AC_FRAME_IN_WORLD while the object table settles. One false frame between
		// true frames is not a return to character select and must not re-arm another portal collapse.
		// A real pre-world screen publishes continuously, so three consecutive frames is still immediate
		// to a player while filtering the observed one-frame loading gaps.
		ConsecutiveOutOfWorldFrames = FMath::Min(ConsecutiveOutOfWorldFrames + 1u, 3u);
		if (ConsecutiveOutOfWorldFrames >= 3u)
		{
			bObservedOutOfWorld = true;
		}
	}
	bOutWorldEntry = Ctx.bInWorld && bObservedOutOfWorld;
	if (Ctx.bInWorld)
	{
		ConsecutiveOutOfWorldFrames = 0;
	}
}

void UAcTeleportGate::TickDebugHold(UWorld* World, bool& bOutHandled)
{
	bOutHandled = false;
	// DEV static hold: show the portal continuously for live tuning, bypassing the teleport flow.
	if (CVarPortalDebugHold.GetValueOnGameThread() != 0)
	{
		if (EnsurePortalSpawned(World))
		{
			bPortalActive = true;
			USceneCaptureComponent2D* CaptureComp = PortalRig.IsValid() ? PortalRig->Capture.Get() : nullptr;
			const float DebugWarp = CVarPortalDebugWarp.GetValueOnGameThread();
			// The capture stays LIVE at all times now (the exit collapse is a geometry animation, so there
			// is never a frozen frame to warm up or freeze).
			if (CaptureComp != nullptr)
			{
				CaptureComp->bCaptureEveryFrame = true;
			}
			// Preview the exit distortion statically: DebugWarp IS the warp amount (0 = undistorted hold,
			// 1 = the extreme peak). bDebugWarpActive gates the world post-process warp in UpdatePortal so
			// the distortion also hits the loaded world behind the composite.
			bDebugWarpActive = DebugWarp > KINDA_SMALL_NUMBER;
			UpdatePortal(World, 1.0f, DebugWarp);
		}
		bOutHandled = true;
		return;
	}
	if ((bPortalActive || PortalWidget.IsValid()) && !bHolding)
	{
		// DebugHold was just turned off -> tear the static portal down.
		DespawnPortal();
	}
}

void UAcTeleportGate::MirrorClientWarp(const FAcTeleportState& T, bool& bOutClientWarpStarted)
{
	bOutClientWarpStarted = bWarpStateInit && !bClientWarpValid && T.bClientWarpValid;
	bWarpStateInit = true;
	bClientWarpValid = T.bClientWarpValid;
	ClientWarp = T.ClientWarp;
	bClientModeValid = T.bClientModeValid;
	bClientInPortalSpace = T.bClientInPortalSpace;
	// Arm the reveal's falling-edge test ONLY while the reveal is actually running. Arming on any warp
	// seen since hold-begin looks equivalent and is not: the client's arc STARTS ~1 s before CM_OFF and
	// can also END before a reveal begins, and then `bSawClientWarp && !bClientWarpValid` is already true
	// on the reveal's first frame -> instant despawn, no reveal at all. That is reachable on every path
	// where bRevealing starts after the arc: a hold that begins on an already-exited publish (the cut
	// edge is suppressed by design at bSawClientExited, so the reveal waits for !bActive at the replay
	// ~24 ms AFTER the arc ends -- ordering, not a race), the kMaxHoldSeconds fail-safe, and the bridge's
	// aborted-teleport release. Worse, it also poisons bTimedDone (`!bSawClientWarp`), so those paths lost
	// their fallback entirely and snapped instead of revealing.
	if (T.bClientWarpValid && (bRevealing || bWorldExitHold || bInboundExitPlaying))
	{
		bSawClientWarp = true;
	}
}

void UAcTeleportGate::TrackPlayerLandblock(const FAcFrameContextV2& Ctx, bool& bOutJump)
{
	// Detect the reposition as a landblock jump (|dLb| > 1 in either axis): the earliest
	// signal, before the client's ack, so the fade hides the destination popping in. A
	// same-landblock recall makes no jump (and needs no streaming), so it is not gated here.
	bOutJump = false;
	bPlayerCellFresh = Ctx.bInWorld && Ctx.PresentationFrame().bHavePlayerLandblock;
	if (bPlayerCellFresh)
	{
		if (bHaveLastLandblock && Ctx.PresentationFrame().PlayerLandblock != LastLandblock)
		{
			const int32 dx = int32((Ctx.PresentationFrame().PlayerLandblock >> 8) & 0xFF) - int32((LastLandblock >> 8) & 0xFF);
			const int32 dy = int32(Ctx.PresentationFrame().PlayerLandblock & 0xFF) - int32(LastLandblock & 0xFF);
			bOutJump = FMath::Abs(dx) > 1 || FMath::Abs(dy) > 1;
		}
		LastLandblock = Ctx.PresentationFrame().PlayerLandblock;
		LastPlayerCell = (LastLandblock << 16) | (Ctx.PresentationFrame().PlayerCellId & 0xFFFFu);
		bHaveLastLandblock = true;
	}
}

void UAcTeleportGate::BeginTransitionHold(UWorld* World, const FAcFrameContextV2& Ctx, const FAcTeleportState& T,
	bool bJump, bool bNewActive, bool bWorldEntry, bool bWorldExitWarp, bool bClientWarpStarted, bool bUseFastHold)
{
	if (bRevealing)
	{
		// (Cancelling a reveal needs no FOV release now: the warp is a material param, and the fresh
		// hold re-drives it to 0 via UpdatePortal.)
	}
	bHolding = true;
	CoveringHoldTicks = 0;
	// A fast hold can lift in the tick that began it, before the end of the tick sees it.
	bWorldWasHidden = true;
	if (AssetPacer)
	{
		AssetPacer->BeginHold();
	}
	++HoldsBegun;
	if (Subsystem != nullptr)
	{
		if (UAcAudioDomain* Audio = Subsystem->GetDomain<UAcAudioDomain>())
		{
			Audio->PlayInterfaceSound(EAcInterfaceSoundCue::TeleportEnter);
		}
	}
	bRevealing = false;
	bReadySent = false;
	bDestinationReady = false;
	bWorldEntryHold = bWorldEntry;
	bWorldExitHold = bWorldExitWarp;
	NativeWorldExitEpoch = bWorldExitWarp ? T.NativeEpoch : 0;
	// Only a fresh rising edge belongs to this transition. The level may still be the previous
	// transition's world-reveal tail when a death/lifestone chain re-arms the hold.
	bInboundExitRequested = !bWorldExitWarp && bClientWarpStarted;
	MaxClientWarp = T.bClientWarpValid ? T.ClientWarp : 0.0f;
	bWorldExitPortalPhase = false;
	bWorldExitConfirmed = false;
	WorldExitPortalStartSeconds = 0.0;
	bInboundExitPlaying = false;
	AcCameraArrival::Clear(Subsystem ? Subsystem->GetWorld() : nullptr); // this world's queued landing pulse dies with the cancelled arrival
	bVisualCompleteAwaitingRelease = false;
	InboundExitStartSeconds = 0.0;
	bExitCueDispatched = false;
	DestinationReadyStartSeconds = 0.0;
	if (bWorldEntry)
	{
		// Consume the entry edge only once a hold actually owns it. A lapped teleport read, DebugHold,
		// or an existing transition can otherwise return before this block and must leave it armed.
		bObservedOutOfWorld = false;
		LastNativeWorldEntryEpoch = T.NativeEpoch;
	}
	// Per-transition, like bSawActive/bSawClientExited: a stale arm would let the NEXT transition's
	// reveal end the instant it began (bSawClientWarp true, bClientWarpValid not yet). The client's own
	// arc has not started at hold begin -- it starts ~1 s before CM_OFF, seconds into the hold.
	// Logout is the exception: its live warp rising edge is what began this hold, so retain that first
	// valid sample to guarantee the outbound arc has a bounded falling-edge release.
	bSawClientWarp = bWorldExitWarp && T.bClientWarpValid;
	bSawActive = T.bActive;
	// Latch the CURRENT exited level so this hold only reveals on a FRESH rising edge. If we begin on
	// a publish that already has the bit set (we missed the window), this suppresses the same-tick
	// reveal; the bActive falling edge still ends the transition safely.
	bSawClientExited = T.bClientExited;
	HoldStartSeconds = FPlatformTime::Seconds();
	ResetTunnelPerf(HoldStartSeconds);
	// A fast request belongs to the next inbound teleport only; use the cached tick-scoped decision so
	// fast-hold expiry cannot diverge between pre-gate cover prediction and BeginTransitionHold (#9947).
	bFastHold = bUseFastHold;
	FastCell = bFastHold ? FastRequestCell : 0;
	FastStartCell = bFastHold ? FastRequestStartCell : 0;
	FastSinceSeconds = HoldStartSeconds;
	bFastRequestPending = false;
	bFastTeleportLive = bFastHold;
	// Exit-sync instrumentation (ADR 0012 P2) -- same clock as the bridge's portal_trace.log.
	UE_LOG(LogAcTeleport, Log, TEXT("[teleport] UE_HOLD tick=%lu (jump=%d newactive=%d worldentry=%d worldexit=%d)"),
		AcTeleportGatePrivate::AcTraceTick(), bJump ? 1 : 0, bNewActive ? 1 : 0, bWorldEntry ? 1 : 0,
		bWorldExitWarp ? 1 : 0);
	// Destination: the bridge's published value is authoritative once it is withholding;
	// otherwise (fade started on the jump, pre-ack) use the frame's current landblock.
	DestLandblock = T.bActive ? T.DestLandblock : Ctx.PresentationFrame().PlayerLandblock;
	DestCellId = T.bActive ? T.DestCellId : Ctx.PresentationFrame().PlayerCellId;
	bDestIndoors = (DestCellId & 0xFFFFu) >= 0x0100u;
	// A fast hold takes the black-fade path: it has no cosmetic exit to wait for.
	const bool bReplacingPortal = PortalRig.IsValid() || bPortalReplacementPending;
	PortalFirstVisibleSeconds = 0.0;
	bPortalActive = !bFastHold && EnsurePortalSpawned(World);
	bPortalReplacementPending = !bFastHold && bReplacingPortal && !bPortalActive;
	BeginSceneHandOver(bWorldEntry, bWorldExitWarp);
	if (bPortalActive)
	{
		if (PortalRig.IsValid())
		{
			PortalRig->Capture->bCaptureEveryFrame = true;
			PortalRig->WorldWarp->BlendWeight = 0.0f;
		}
		UpdatePortal(World, 0.0f, 0.0f);
	}
	else { StartHoldFade(World); }
	if (const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> Audit =
		Ctx.Reader ? Ctx.Reader->GetNativePresentationAudit() : nullptr)
	{
		const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
		const FAcNativeSessionUpdate* Update = Lobby ? Lobby->GetNativeUpdate() : nullptr;
		if (bWorldExitWarp ? Update != nullptr : T.bActive)
		{
			Audit->CompleteDelivery(bWorldExitWarp ? EAcNativePresentationKind::Logout : EAcNativePresentationKind::Teleport,
				bWorldExitWarp ? Update->WorldEntrySequence : T.TeleportSeq,
				bPortalActive ? EAcNativePresentationResult::Started : (bFastHold ? EAcNativePresentationResult::Skipped :
					EAcNativePresentationResult::Failed), FPlatformTime::Seconds(), TEXT("portal rig unavailable"));
		}
	}
	UE_LOG(LogAcTeleport, Log, TEXT("[teleport] hold begin (jump=%d entry=%d exit=%d active=%d visual=%s) dest lb=0x%04X cell=0x%08X"),
		bJump ? 1 : 0, bWorldEntry ? 1 : 0, bWorldExitWarp ? 1 : 0, T.bActive ? 1 : 0,
		bFastHold ? TEXT("fast") : (bPortalActive ? TEXT("portal") : TEXT("fade")),
		DestLandblock, DestCellId);
}

void UAcTeleportGate::RefineDestination(const FAcTeleportState& T, uint32 NativeEntryCellId)
{
	// Refine the destination before readiness can authorize the visual handoff. Early teleport detection can
	// initially publish the pre-reposition cell; checking that stale landblock first could expose a destination
	// whose own terrain/objects have not been validated yet.
	if (T.bActive || NativeEntryCellId)
	{
		bSawActive = bSawActive || T.bActive;
		const uint32 CellId = T.bActive ? T.DestCellId : NativeEntryCellId;
		const uint32 Landblock = T.bActive ? T.DestLandblock : NativeEntryCellId >> 16u;
		if (DestLandblock != Landblock || (T.NativeEpoch && DestCellId != CellId))
		{
			if (bInboundExitPlaying)
			{
				// A destination refinement or chained teleport invalidates the world currently behind the
				// cosmetic exit. Return to the opaque tunnel and replay the full fixed arc only after the
				// replacement destination becomes ready.
				bInboundExitPlaying = false;
				AcCameraArrival::Clear(Subsystem ? Subsystem->GetWorld() : nullptr); // this world's queued landing pulse dies with the cancelled arrival
				InboundExitStartSeconds = 0.0;
				ResetTunnelPerf(FPlatformTime::Seconds());
				UE_LOG(LogAcTeleport, Log,
					TEXT("[teleport] destination changed during fixed exit -> return to tunnel"));
			}
			DestLandblock = Landblock;
			DestCellId = CellId;
			bDestIndoors = (DestCellId & 0xFFFFu) >= 0x0100u;
			bReadySent = false;
			bDestinationReady = false;
			DestinationReadyStartSeconds = 0.0;
			ForgetOpenParts();
		}
	}
}

void UAcTeleportGate::UpdateDestinationReadiness(double Now, bool bNativeArrived, bool& bOutAssetsReady)
{
	// Compute destination readiness independently from the cosmetic exit. Either side can win the race:
	// cached terrain may be ready before the hidden client wants to exit, while a cold Remastered window can
	// trail the client's native arc. Only their conjunction starts the fixed visual below.
	// A fast hold has no floor; it waits instead for the player to have arrived (IsFastDestinationConfirmed).
	// The early begin publishes the pre-teleport cell first, and that landblock is already streamed. One that
	// has not arrived in time becomes an ordinary hold: its floor has long passed, so it reveals on the usual
	// readiness and release.
	const bool bFastArrived = bFastHold && IsFastDestinationConfirmed();
	if (bFastHold && !bFastArrived && Now - FastSinceSeconds > kFastHoldConfirmSeconds)
	{
		bFastHold = false;
		UE_LOG(LogAcTeleport, Log,
			TEXT("[teleport] fast hold: player not at 0x%08X after %.1f s (dest lb=0x%04X) -> ordinary hold"),
			FastCell, kFastHoldConfirmSeconds, DestLandblock);
	}
	const bool bMinHoldElapsed = bFastHold ? bFastArrived : (Now - HoldStartSeconds) >= kMinHoldSeconds;
	bOutAssetsReady = bNativeArrived && CVarPortalDebugBlockDestinationReady.GetValueOnGameThread() == 0 &&
		AreDestinationAssetsReady();
	// The duration floor belongs to the logical transition, not the fixed cosmetic exit.
	bDestinationReady = bMinHoldElapsed && bOutAssetsReady;
	if (bDestinationReady)
	{
		if (DestinationReadyStartSeconds <= 0.0)
		{
			DestinationReadyStartSeconds = Now;
		}
	}
	else
	{
		DestinationReadyStartSeconds = 0.0;
	}
}

void UAcTeleportGate::SampleTunnelFrame(float Dt)
{
	if (bPortalActive && !bWorldExitHold && !bInboundExitPlaying && !bRevealing
		&& !bVisualCompleteAwaitingRelease
		&& Dt > 0.0f)
	{
		const double FrameSeconds = double(Dt);
		++TunnelFrameCount;
		TunnelFrameSeconds += FrameSeconds;
		TunnelWorstFrameSeconds = FMath::Max(TunnelWorstFrameSeconds, FrameSeconds);
		TunnelFramesBelow30 += FrameSeconds > (1.0 / 30.0) ? 1u : 0u;
		TunnelFramesBelow45 += FrameSeconds > (1.0 / 45.0) ? 1u : 0u;
		if (bLastFrameRenderedWorld)
		{
			++TunnelWorldFrames;
			TunnelWorldFrameSeconds += FrameSeconds;
		}
	}
}

void UAcTeleportGate::UpdateExitIntent(const FAcTeleportState& T, double Now, bool bClientWarpStarted,
	bool bClientExitedEdge, bool bAssetsReady)
{
	if (!bWorldExitHold && (bClientWarpStarted || bClientExitedEdge || (T.NativeEpoch && bDestinationReady)))
	{
		// The hidden client is ready to leave portal space. This is intentionally only an intent latch:
		// if Remastered streaming trails it, keep showing the ordinary moving tunnel instead of freezing
		// the extreme collapse frame. Once both sides are ready, UE owns one constant cosmetic exit.
		bInboundExitRequested = true;
	}
	const bool bIntentGraceElapsed = DestinationReadyStartSeconds > 0.0
		&& (Now - DestinationReadyStartSeconds) >= kMissingExitIntentGraceSeconds;
	if (ShouldSynthesizeInboundExit(bWorldExitHold, bDestinationReady, bSawActive,
		bInboundExitRequested, bIntentGraceElapsed))
	{
		// A stale bridge or missed native edge must degrade to the same fixed arc, not a 30 s covered stall.
		// The grace is long enough for the measured warm native edge to win and is reset if readiness lapses.
		bInboundExitRequested = true;
		UE_LOG(LogAcTeleport, Log,
			TEXT("[teleport] native exit intent missing after ready grace -> fixed fallback exit"));
	}

	if (bHolding && T.bClientWarpValid)
	{
		MaxClientWarp = FMath::Max(MaxClientWarp, T.ClientWarp);
	}
	if (bPortalActive && bInboundExitRequested && !bWorldExitHold && !bInboundExitPlaying && !bRevealing
		&& !bVisualCompleteAwaitingRelease && bAssetsReady)
	{
		bInboundExitPlaying = true;
		InboundExitStartSeconds = Now;
		TunnelWallSeconds = FMath::Max(0.0, Now - TunnelPerfStartSeconds);
		bTunnelPerfFrozen = true;
		// Lead the collapse with the exit cue: the portal begins collapsing this frame, so the cue fires
		// now rather than trailing to the drop/despawn edge in the reveal/release block (issue #1496).
		DispatchTeleportExitCueOnce();
		UE_LOG(LogAcTeleport, Log,
			TEXT("[teleport] client exit requested + destination ready -> fixed inbound cosmetic exit"));
	}
}

void UAcTeleportGate::PublishDestinationReadyIfAllowed(const FAcTeleportState& Teleport)
{
	// Tell the bridge to release the ack once the destination has streamed -- but ONLY after we
	// have seen the bridge publish AC_TP_ACTIVE (bSawActive). The bridge captures its ue_ready_seq
	// baseline in BeginHold and releases only when the seq advances PAST that baseline. Our fade can
	// start earlier, on the landblock jump (active=0), and a light/cached/indoor destination is often
	// already realized by then. If we published ue_ready during that pre-active window, the bridge
	// would baseline at our already-advanced seq and never see the required advance -- stranding every
	// fast teleport on the then-15 s fail-safe (ADR 0012 P1, live-caught 2026-07-12). Gating on bSawActive
	// guarantees our seq bump lands after BeginHold, so a genuinely-ready destination releases promptly.
	// (With early detection the bridge now BeginHolds at 0xF751, so bSawActive -- and thus our first
	// ready -- is gated to that early begin; a dest refinement clears bReadySent so we re-publish.)
	// Hold portal-space until the destination's COMPLETE STREAMING WINDOW (Streamer) AND its MIRRORED OBJECTS
	// (Mirror: AreObjectsInLandblockRealized, ADR 0014 P2c) are all realized -- otherwise
	// the portal drops onto a new NPC still streaming its setup and it flashes a ref/T-pose on reveal.
	// The mirror gate is destination-scoped (the DestLandblock word) to match IsLandblockRealized and
	// never over-hold on a distant edge object; the 30 s bridge fail-safe backstops any pathology.
	// For the authored portal visual, the variable wait ends in the undistorted tunnel and the native ACK
	// remains withheld through the fixed cosmetic exit. That prevents server control from resuming behind
	// a still-opaque transition. A stale bridge or missed edge runs this same fixed exit after the ready
	// grace; the black-fade fallback has no two-source collapse and releases normally.
	const bool bVisualReadyForControl = !bPortalActive || bVisualCompleteAwaitingRelease;
	if (!bReadySent && bSawActive && bDestinationReady && bVisualReadyForControl)
	{
		if (Teleport.NativeEpoch)
		{
			UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
			if (!Lobby || !Lobby->RequestNativeTeleportReady(Teleport.NativeEpoch, Teleport.TeleportSeq, DestCellId))
			{
				return;
			}
		}
		else
		{
			Subsystem->PublishStreamReady(DestLandblock);
		}
		bReadySent = true;
		UE_LOG(LogAcTeleport, Log,
			TEXT("[teleport] destination bulk realized (window + objects + biome) -> ue_ready lb=0x%04X"),
			DestLandblock);
	}
}

void UAcTeleportGate::TickHoldRelease(UWorld* World, const FAcTeleportState& T, bool bClientExitedEdge)
{
	const bool bReleased = bSawActive && !T.bActive;
	// If no substantial client arc was observed, preserve the old CM_OFF-timed visual release for both
	// portal and black-fade assets. The portal path then runs its smooth timed ramp; native control remains
	// independently gated by AC_TP_ACTIVE and the withheld ACK.
	const bool bFallbackClientExitReleased = bSawActive && bClientExitedEdge && bDestinationReady
		&& (!bPortalActive || MaxClientWarp < kClientWarpPeakThreshold);
	bSawClientExited = T.bClientExited;
	const bool bMaxHold = (FPlatformTime::Seconds() - HoldStartSeconds) > kMaxHoldSeconds;
	// Login has no PlayerTeleport hook edge. Its witnessed out-of-world -> in-world transition starts a
	// local visual hold; if no bridge hold materializes, release it as soon as the same complete readiness
	// predicate is satisfied. If AC_TP_ACTIVE does arrive, the normal ack-coupled release owns the handoff.
	// Native already sent its initial LoginComplete. There is no bridge ACK to wait for
	// after the shared destination readiness and fixed exit have completed.
	const bool bEntryBridgeGraceElapsed = T.NativeEpoch ||
		(FPlatformTime::Seconds() - HoldStartSeconds) >= kWorldEntryBridgeGraceSeconds;
	const bool bEntryReadyWithoutBridge = bWorldEntryHold && !bSawActive && bDestinationReady
		&& bEntryBridgeGraceElapsed;
	// A fast hold lifts once ue_ready is out for its landblock and the view has the player there too, without
	// waiting for the client to finish portal space. Waiting for ue_ready (which needs the bridge's active
	// hold) keeps a later AC_TP_ACTIVE edge from starting a second, ordinary hold after the cover is gone.
	const bool bFastReleased = bFastHold && bReadySent && bDestinationReady && IsFastDestinationConfirmed();
	if ((bReleased || bFallbackClientExitReleased || bEntryReadyWithoutBridge || bFastReleased || bMaxHold)
		&& (!bInboundExitPlaying || bMaxHold) && bHolding)
	{
		const TCHAR* PerfReason = bVisualCompleteAwaitingRelease ? TEXT("fixed_exit")
			: bFastReleased ? TEXT("fast")
			: (bReleased ? TEXT("bridge_release")
				: (bFallbackClientExitReleased ? TEXT("client_exit_fallback")
					: (bEntryReadyWithoutBridge ? TEXT("entry_without_bridge") : TEXT("max_hold"))));
		LogTunnelPerf(FPlatformTime::Seconds(), PerfReason);
		// Fallback release paths (stale-timed reveal, black fade, world entry) still cue here; when the
		// fixed cosmetic exit already cued at collapse-start, the latch makes this a no-op (issue #1496).
		DispatchTeleportExitCueOnce();
		if (bMaxHold && bInboundExitPlaying)
		{
			DespawnPortal();
			bInboundExitPlaying = false;
			AcCameraArrival::Clear(Subsystem ? Subsystem->GetWorld() : nullptr); // this world's queued landing pulse dies with the cancelled arrival
			bVisualCompleteAwaitingRelease = true;
		}
		if (bVisualCompleteAwaitingRelease)
		{
			// The fixed visual already finished. The late bridge edge only restores
			// native control; do not manufacture another reveal animation here.
			bHolding = false;
			bInboundExitRequested = false;
			bDestinationReady = false;
			bWorldEntryHold = false;
			bVisualCompleteAwaitingRelease = false;
			InboundExitStartSeconds = 0.0;
			UE_LOG(LogAcTeleport, Log, TEXT("[teleport] control gate released after fixed inbound visual"));
			return;
		}
		else if (bPortalActive)
		{
			// Keep the capture LIVE through the exit: the collapse is a GEOMETRY animation (the tunnel mesh
			// shrinks away to a point in 3D), so freezing PortalRT here would leave only 2D tricks on a dead
			// image -- which read as a wipe. The rig neutralises the unbound WorldWarp blendable in the
			// capture's own view, so it can't double-warp the live portal. Capture the current (normal)
			// FOV as the ramp target so SetFOV lands back exactly where normal camera control expects it.
			// (No FOV capture: the exit is a screen-space remap now, so the camera is never touched.)
			// Exit-sync instrumentation (ADR 0012 P2): stamped with GetTickCount -- the SAME clock the
			// bridge's portal_trace.log uses -- so UE_REVEAL can be diffed straight against the bridge's
			// TELE_HOOK / ACK_WITHHELD / REPLAY / CM_OFF edges from one recall.
			UE_LOG(LogAcTeleport, Log, TEXT("[teleport] UE_REVEAL tick=%lu (released=%d fallbackexit=%d entryready=%d maxhold=%d)"),
				AcTeleportGatePrivate::AcTraceTick(), bReleased ? 1 : 0, bFallbackClientExitReleased ? 1 : 0, bEntryReadyWithoutBridge ? 1 : 0,
				bMaxHold ? 1 : 0);
			bRevealing = true;
			RevealStartSeconds = FPlatformTime::Seconds();
		}
		else
		{
			// Fallback black-fade path (assets not imported): hand off to the P1 camera fade.
			RevealFade(World);
			bHolding = false;
		}
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] reveal begin (%s, %s)"),
			bFastReleased ? TEXT("fast hold, destination streamed")
			: bMaxHold && !bReleased && !bFallbackClientExitReleased && !bEntryReadyWithoutBridge ? TEXT("UE max-hold backstop")
				: (bFallbackClientExitReleased ? TEXT("client exited fallback")
					: (bEntryReadyWithoutBridge ? TEXT("world entry ready") : TEXT("bridge released"))),
			bPortalActive ? TEXT("FOV warp") : TEXT("black fade"));
		if (const FString Open = bDestinationReady || bWorldExitHold ? FString() : DescribeOpenParts(); !Open.IsEmpty())
		{
			UE_LOG(LogAcTeleport, Warning, TEXT("[teleport] lb=0x%04X revealed unfinished after %.1f s; %s"),
				DestLandblock, FPlatformTime::Seconds() - HoldStartSeconds, *Open);
		}
	}
}

void UAcTeleportGate::OnBridgeLost()
{
	InvalidateTickTeleportCache();
	StopPacingAssets(); // out of the world this domain does not tick
	const bool bStillConnected = (Subsystem && Subsystem->GetReader()
		&& Subsystem->GetReader()->IsConnected()) || IsNativeReturningToRoster();
	if (bStillConnected && bWorldExitConfirmed && !bHolding)
	{
		return; // retain the completed portal frame until the roster's next tick
	}
	if (bStillConnected && bHolding && bWorldExitHold)
	{
		// Character-select tears down world actors through this callback too. The isolated
		// portal capture must survive that teardown and finish before the roster appears.
		if (HasLeftWorld() && !IsNativeReturningToRoster())
		{
			return; // let go of early: the roster is still to come, and the tunnel runs on until it does
		}
		ConfirmWorldExit(FPlatformTime::Seconds());
		AdvanceWorldExitVisual(Subsystem->GetWorld(), FPlatformTime::Seconds());
		return;
	}
	if (!bStillConnected)
	{
		bObservedWorldSession = false;
	}
	if (bHolding)
	{
		LogTunnelPerf(FPlatformTime::Seconds(), TEXT("bridge_lost"));
	}
	if (bHolding && bWorldExitHold)
	{
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] world-exit hold complete -> pre-world teardown"));
	}
	// Never leave the screen black if the bridge vanishes mid-hold. (No FOV to release: the exit warp is a
	// material param and DespawnPortal tears down the composite + blendable that carry it.)
	if (bHolding && Subsystem != nullptr)
	{
		if (APlayerCameraManager* Cm = AcTeleportGatePrivate::CameraManager(Subsystem->GetWorld()))
		{
			Cm->SetManualCameraFade(0.0f, FLinearColor::Black, false);
		}
	}
	DespawnPortal();
	ResetState();
}

void UAcTeleportGate::OnWorldPresentationHibernated()
{
	StopPacingAssets(); // hibernated, this domain does not tick
	if (bHolding && !bWorldExitHold)
	{
		if (bSawActive && !bReadySent && Subsystem != nullptr)
		{
			FAcBridgeReader* Reader = Subsystem->GetReader();
			FAcTeleportState T;
			if (Reader != nullptr && Reader->ReadTeleport(T) && T.bActive)
			{
				const uint32 AckCellId = T.DestCellId != 0u ? T.DestCellId : DestCellId;
				const uint32 AckLandblock = T.DestLandblock != 0u ? T.DestLandblock : DestLandblock;
				bool bAcked = false;
				if (T.NativeEpoch != 0u)
				{
					if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
					{
						bAcked = AckCellId != 0u
							&& Lobby->RequestNativeTeleportReady(T.NativeEpoch, T.TeleportSeq, AckCellId);
					}
				}
				else
				{
					Subsystem->PublishStreamReady(AckLandblock);
					bAcked = true;
				}
				if (bAcked)
				{
					bReadySent = true;
					LastTeleportSeq = T.TeleportSeq;
					LastHibernatedAckCellId = AckCellId;
					UE_LOG(LogAcTeleport, Log,
						TEXT("[teleport] hibernated mid-hold -> immediate ue_ready seq=%u cell=0x%08X"),
						T.TeleportSeq, AckCellId);
				}
			}
		}
		if (Subsystem != nullptr)
		{
			if (APlayerCameraManager* Cm = AcTeleportGatePrivate::CameraManager(Subsystem->GetWorld()))
			{
				Cm->SetManualCameraFade(0.0f, FLinearColor::Black, false);
			}
		}
		DespawnPortal();
		EndSceneHandOver();
		bHolding = false;
		bDestinationReady = false;
		bWorldEntryHold = false;
		bInboundExitRequested = false;
		bInboundExitPlaying = false;
		bRevealing = false;
		bVisualCompleteAwaitingRelease = false;
		AcCameraArrival::Clear(Subsystem ? Subsystem->GetWorld() : nullptr);
	}
}

void UAcTeleportGate::TickHibernatedTeleport(const FAcFrameContextV2& Ctx, bool bHaveT, const FAcTeleportState& T)
{
	if (!bHaveT || Subsystem == nullptr)
	{
		return;
	}
	if (!bSeqInit)
	{
		LastTeleportSeq = T.NativeEpoch && T.bActive ? T.TeleportSeq - 1u : T.TeleportSeq;
		bSeqInit = true;
	}
	if (T.NativeEpoch != 0u && Ctx.bInWorld && T.NativeEpoch != LastNativeWorldEntryEpoch)
	{
		LastNativeWorldEntryEpoch = T.NativeEpoch;
		bObservedOutOfWorld = false;
	}
	if (T.NativeEpoch != 0u && T.bNativeLogoffRequested)
	{
		if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
		{
			Lobby->RequestNativeLogoffCovered(T.NativeEpoch);
		}
	}
	if (!T.bActive)
	{
		bReadySent = false;
		LastHibernatedAckCellId = 0;
		return;
	}

	const uint32 AckCellId = T.DestCellId != 0u ? T.DestCellId : Ctx.PresentationFrame().PlayerCellId;
	const uint32 AckLandblock = T.DestLandblock != 0u ? T.DestLandblock : (AckCellId >> 16);
	const bool bNeedAck = (T.TeleportSeq != LastTeleportSeq) || !bReadySent
		|| (AckCellId != 0u && AckCellId != LastHibernatedAckCellId);
	if (!bNeedAck)
	{
		return;
	}

	bool bAcked = false;
	if (T.NativeEpoch != 0u)
	{
		if (AckCellId == 0u)
		{
			return;
		}
		if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
		{
			bAcked = Lobby->RequestNativeTeleportReady(T.NativeEpoch, T.TeleportSeq, AckCellId);
		}
	}
	else
	{
		Subsystem->PublishStreamReady(AckLandblock);
		bAcked = true;
	}

	if (!bAcked)
	{
		return;
	}
	bReadySent = true;
	LastTeleportSeq = T.TeleportSeq;
	LastHibernatedAckCellId = AckCellId;
	if (const TSharedPtr<FAcNativePresentationAudit, ESPMode::ThreadSafe> Audit =
		Ctx.Reader ? Ctx.Reader->GetNativePresentationAudit() : nullptr)
	{
		Audit->CompleteDelivery(EAcNativePresentationKind::Teleport, T.TeleportSeq,
			EAcNativePresentationResult::Skipped, FPlatformTime::Seconds(),
			TEXT("world presentation hibernated"));
	}
	UE_LOG(LogAcTeleport, Log,
		TEXT("[teleport] hibernated -> immediate ue_ready seq=%u lb=0x%04X cell=0x%08X"),
		T.TeleportSeq, AckLandblock, AckCellId);
}

// Scripted capture (mcp/shot_director.py) waits on this after a teleport: the client has arrived well before the
// view leaves portal space, and a frame taken in between is the tunnel or a half-streamed world (#3748). The client
// can also report the new cell a few frames before the hold begins, so `holds` lets a script wait for its own.
static void RunTeleportStatus(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcTeleportGate* Gate = Bridge ? Bridge->GetDomain<UAcTeleportGate>() : nullptr;
	if (!Gate)
	{
		// Error so the editor's ExecConsole tool reports the call as failed.
		Output.Log(ELogVerbosity::Error, TEXT("AC_TELEPORT refused: no bridge in this world (start PIE)"));
		return;
	}
	// A lost bridge resets the gate without a reveal, so holding=0 alone does not mean the world shows.
	Output.Logf(TEXT("AC_TELEPORT holding=%d holds=%d connected=%d"), Gate->IsHolding() ? 1 : 0, Gate->GetHoldsBegun(),
		Bridge->IsBridgeConnected() ? 1 : 0);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcTeleportStatusCommand(
	TEXT("ac.Teleport.Status"),
	TEXT("Print the teleport gate state: AC_TELEPORT holding=1 while portal space (or its reveal) stands in for ")
	TEXT("the world, 0 once the world shows; holds=N counts the holds begun; connected=0 when the bridge is lost."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunTeleportStatus));
