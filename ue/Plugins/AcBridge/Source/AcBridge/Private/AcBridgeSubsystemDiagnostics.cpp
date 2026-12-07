// Bridge-tick diagnostics and dev tooling for UAcBridgeSubsystem: the ac.LoadAsset console
// command, the tick-gap warning, the periodic status line and the AC_SCREENSHOT one-shot. Split
// out of AcBridgeSubsystem.cpp for file-size hygiene -- verbatim code motion, no behavior change.
#include "AcBridgeSubsystem.h"

#include "AcBridgeReaderTypes.h"
#include "AcPresentationFrameDomain.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcWorldStreamer.h"
#include "AcScreenshot.h"
#include "AcBridgeLog.h"

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "UObject/UObjectGlobals.h"

// Packaging smoke test: force-load an asset by object path and log where it landed. Proves a
// cooked asset deserializes from the mounted pak in a packaged (editor-less) build -- the check
// the P0 boot validation lacked (ADR 0004). E.g.:
//   AC.exe -ExecCmds="ac.LoadAsset /Game/AcAssets/setup_0x02000001/setup_0x02000001.setup_0x02000001, quit"
static FAutoConsoleCommand GAcLoadAssetCmd(
	TEXT("ac.LoadAsset"),
	TEXT("ac.LoadAsset <ObjectPath> -- StaticLoadObject the asset and log success/failure."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOG(LogAcBridge, Warning, TEXT("ac.LoadAsset: missing <ObjectPath> argument"));
			return;
		}
		const FString& Path = Args[0];
		UObject* Obj = StaticLoadObject(UObject::StaticClass(), nullptr, *Path);
		if (Obj)
		{
			UE_LOG(LogAcBridge, Display, TEXT("ac.LoadAsset OK: %s -> %s"), *Path, *Obj->GetFullName());
		}
		else
		{
			UE_LOG(LogAcBridge, Error, TEXT("ac.LoadAsset FAILED: %s did not load"), *Path);
		}
	}));

// A hole in the 2 s periodic status line is what a tick gap looks like from the log; warn on
// resume from any gap that would have produced one.
static constexpr double TickGapWarnSeconds = 2.0;

void UAcBridgeSubsystem::NoteTickGap()
{
	// Tick-gap diagnostic (issue #1186). A silence in the periodic status line reads like a
	// game-thread stall; the engine frame counter says whether the engine loop kept running.
	// The editor ticks and draws a PIE world only while Slate is not in responsive mode (a
	// window move/resize, or a held mouse button on an editor widget), and the engine loop
	// keeps iterating meanwhile, so that case shows hundreds of engine frames across the gap
	// where a loop that never completed a frame shows none. The gap is measured from the END
	// of the previous tick (FAcBridgeTickExitStamp), so a long tick of our own is not reported
	// as a gap without one. Cheap in every world type: two clock reads per tick (entry check
	// and exit stamp).
	if (LastTickSeconds <= 0.0)
	{
		return;
	}
	const double GapSeconds = FPlatformTime::Seconds() - LastTickSeconds;
	if (GapSeconds < TickGapWarnSeconds)
	{
		return;
	}
	const uint64 EngineFrames = GFrameCounter - LastTickEngineFrame;
	UE_LOG(LogAcBridge, Warning,
		TEXT("bridge tick resumed after %.1fs without a tick (%llu engine frames elapsed): %s"),
		GapSeconds, static_cast<unsigned long long>(EngineFrames),
		EngineFrames <= 1
			? TEXT("the engine loop did not complete a frame either (game thread blocked or waiting, or the process suspended); profile the engine loop, not this domain")
			: TEXT("the world was not ticked while the engine loop ran -- paused, or (editor only) Slate's responsive-mode throttle during a window move/resize or a held mouse button on an editor widget; not a game-thread stall"));
}

void UAcBridgeSubsystem::LogPeriodicStatus(const AcBridgeFrame* Frame)
{
	const TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> WorldContext =
		PresentationFrame->GetWorldPresentationContext();
	const uint32 PlayerCellId = WorldContext.IsValid() ? WorldContext->PlayerCellId : 0;
	const bool bIndoors = WorldContext.IsValid() && WorldContext->bSuppressOverworld;

	const double NowLog = FPlatformTime::Seconds();
	if (NowLog >= NextLogSeconds)
	{
		NextLogSeconds = NowLog + 2.0;
		int32 RealMeshes = 0, SkeletalActors = 0, PlaceholderCubes = 0;
		Mirror->CountMirroredActorKinds(RealMeshes, SkeletalActors, PlaceholderCubes);
		const int32 Mirrored = Mirror->GetMirroredActorCount();
		// The mirrored- and streamed-actor counts read through the domains' const accessors
		// (ADR 0010 P5/P6); the dispatch above already ran, so these are THIS tick's post-mirror,
		// post-streaming counts. "cubes" counts actual placeholder cubes: empty anchors (pending, or
		// a Setup that is empty by design, issue #1532) are in the mirrored total but no bucket.
		UE_LOG(LogAcBridge, Log, TEXT("frame %llu: %u objects in-world, %d mirrored actors (%d real meshes / %d skeletal / %d cubes), %d terrain + %d scene + %d scenery + %d envcell actors, player 0x%08X cell 0x%08X%s"),
			static_cast<unsigned long long>(Frame->header.frame_index),
			Frame->header.object_count, Mirrored, RealMeshes, SkeletalActors, PlaceholderCubes,
			Streamer->GetTerrainActorCount(), Streamer->GetSceneActorCount(),
			Streamer->GetSceneryActorCount(), Streamer->GetEnvCellActorCount(),
			Frame->header.player_object_id, PlayerCellId, bIndoors ? TEXT(" [indoors]") : TEXT(""));
		if (UAcCharacterPresentationDomain* Characters = GetDomain<UAcCharacterPresentationDomain>())
		{
			int32 Total = 0;
			int32 Raw = 0;
			Characters->CountRuntimeRigBindings(Total, Raw);
			// Companion detail to the 2s frame heartbeat above; the heartbeat already
			// carries the skeletal actor count, so this binding breakdown is Verbose.
			UE_LOG(LogAcBridge, Verbose, TEXT("runtime skeletal bindings: %d total, %d raw (includes held poses)"), Total, Raw);
		}
	}
}

void UAcBridgeSubsystem::TickDevScreenshot(double Now)
{
	// Dev-only: one screenshot ~5s after the mirror first populates (env AC_SCREENSHOT). The value
	// selects the mode (viewport|ui|editor); any other non-empty value (e.g. the historical
	// AC_SCREENSHOT=1) keeps the original scene-only capture.
	if (!bScreenshotDone && Mirror->GetMirroredActorCount() > 0)
	{
		if (FirstMirrorSeconds == 0.0)
		{
			FirstMirrorSeconds = Now;
		}
		else
		{
			const FString Requested = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_SCREENSHOT"));
			if (Now - FirstMirrorSeconds > 5.0 && !Requested.IsEmpty())
			{
				bScreenshotDone = true;
				// An unrecognized value (the historical AC_SCREENSHOT=1) keeps the original
				// scene-only capture rather than silently changing what that env var produced.
				const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(Requested);
				if (Mode == nullptr)
				{
					Mode = AcScreenshot::FindMode(TEXT("viewport"));
				}
				check(Mode != nullptr);
				UE_LOG(LogAcBridge, Log, TEXT("requested screenshot 'ac_mirror': mode=%s -> %s"),
					Mode->Name, *AcScreenshot::Request(*Mode, AcScreenshot::DefaultFileStem));
			}
		}
	}
}
