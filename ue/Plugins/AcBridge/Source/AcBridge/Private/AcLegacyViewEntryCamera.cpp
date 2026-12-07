#include "AcLegacyViewDomain.h"

#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcFrameContext.h"
#include "AcLegacyViewUtilities.h"
#include "AcOriginalViewEntryContent.h"
#include "AcOriginalViewScene.h"
#include "AcTeleportGate.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"

// #7142: the camera ticks before this domain, so the frame on which the emulated Original View is shown or hidden was
// posed for the other view. These hand the camera over inside this domain's tick instead of a frame later.

/** The longest an entry waits for the native viewer's pose: a few frames normally answer it. */
static constexpr double MaxEntryPoseWaitSeconds = 0.25;

bool UAcLegacyViewDomain::ShouldWarmEntryPose() const
{
	if (Mode != EAcLegacyViewMode::Remastered || bUiPreviewActive || !bLatestInWorld || !IsEnabled() || !Subsystem)
	{
		return false;
	}
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	const int32 Source = GetOriginalViewSource();
	if (!Reader || !Reader->IsNative() || Source == OriginalViewRetailFrame || Source == OriginalViewUiOnly)
	{
		return false;
	}
	// Portal space and teleport holds: the viewer restarts (a new generation) once the player is placed, so no pose
	// from before the hold can be applied to an entry after it.
	const UAcTeleportGate* Gate = Subsystem->GetDomain<UAcTeleportGate>();
	return !(Gate && Gate->IsHolding());
}

bool UAcLegacyViewDomain::ApplyEntryCameraPose()
{
	UAcCameraDomain* Camera = Mode == EAcLegacyViewMode::Remastered && Subsystem
		? Subsystem->GetDomain<UAcCameraDomain>() : nullptr;
	if (!Camera)
	{
		return EmulationEntryRequestFrame != GFrameCounter;
	}
	const UAcTeleportGate* Gate = Subsystem->GetDomain<UAcTeleportGate>();
	return ApplyEntryCameraPose(*Camera, FPlatformTime::Seconds(), Gate && Gate->IsHolding());
}

bool UAcLegacyViewDomain::ApplyEntryCameraPose(UAcCameraDomain& Camera, double Now, bool bTeleportHolding)
{
	if (bTeleportHolding)
	{
		// #7449: the portal composite covers the world through the hold (Classic's tunnel once Original View shows),
		// so the entry does not wait for a pose: waiting out the hold outlived the entry's deadline. The pose the
		// camera holds may be from before the player was moved, so none is applied; once shown, the camera follows
		// the native viewer every frame and the arrival reveals Original View's own destination frame.
		EntryPoseWaitStartSeconds = 0.0;
		return true;
	}
	const UAcCameraDomain::EOriginalViewEntryPose Pose = Camera.GetOriginalViewEntryPose();
	if (EmulationEntryRequestFrame == GFrameCounter && Pose != UAcCameraDomain::EOriginalViewEntryPose::Ready)
	{
		// Requested in this tick, after the camera ticked: only a warm viewer (#6113) has the entry's pose already.
		return false;
	}
	if (Pose == UAcCameraDomain::EOriginalViewEntryPose::Waiting)
	{
		// The native viewer has not answered: the eye fallback is not where Original View will look. The wait is
		// capped (#7157): a viewer that never answers shows Original View from the camera it has, as before #7142.
		if (EntryPoseWaitStartSeconds < 0.0)
		{
			return true;
		}
		if (EntryPoseWaitStartSeconds == 0.0)
		{
			EntryPoseWaitStartSeconds = Now;
			UE_LOG(LogAcLegacyView, Display, TEXT("emulation entry waiting for the camera's Original View pose"));
		}
		if (Now - EntryPoseWaitStartSeconds < MaxEntryPoseWaitSeconds)
		{
			return false;
		}
		UE_LOG(LogAcLegacyView, Warning, TEXT("emulation entry stopped waiting for the camera's pose after %.2f s"),
			Now - EntryPoseWaitStartSeconds);
		EntryPoseWaitStartSeconds = -1.0;
		return true;
	}
	EntryPoseWaitStartSeconds = 0.0;
	bEntryCameraPoseApplied = Camera.ApplyOriginalViewEntryPose();
	return true;
}

/** An entry still waiting after this long says why, once. */
static constexpr double EntryWaitReportSeconds = 0.25;
/** When the entry's scene is reported again after Show: before the owner gave up on a blank entry (0.6 s, #7157). */
static constexpr double EntrySettleReportSeconds = 0.3;

void UAcLegacyViewDomain::NoteEntryProgress(bool bEntryPoseWaiting, bool bSceneReady, double Now)
{
	if (EntryProgress.RequestFrame != EmulationEntryRequestFrame)
	{
		EntryProgress = {};
		EntryProgress.RequestFrame = EmulationEntryRequestFrame;
		EntryProgress.StartSeconds = Now;
	}
	EntryProgress.WaitReason.Reset();
	if (bEmulationEntryPending)
	{
		if (!Emulation)
		{
			return;
		}
		const bool bSizeMismatch = EmulationCaptureSize != FIntPoint::ZeroValue &&
			Emulation->GetSize() != EmulationCaptureSize;
		const TCHAR* Reason = bEntryPoseWaiting ? TEXT("camera_pose")
			: !bSceneReady ? Emulation->GetLastFailure()
			: !Emulation->HasEntitySource() ? TEXT("entity_content")
			: bSizeMismatch ? TEXT("capture_size")
			: TEXT("show");
		const bool bContentHold = !bEntryPoseWaiting && bSceneReady && Emulation->HasEntitySource() && !bSizeMismatch
			&& *EntryContentGap;
		// Kept each tick, so a bug snapshot taken mid-entry says what it waits for (#7229).
		EntryProgress.WaitReason = bContentHold ? FString::Printf(TEXT("content_hold for %s"), EntryContentGap) : FString(Reason);
		EntryProgress.WaitSeconds = Now - EntryProgress.StartSeconds;
		if (EntryProgress.bWaitReported || EntryProgress.WaitSeconds < EntryWaitReportSeconds)
		{
			return;
		}
		EntryProgress.bWaitReported = true;
		UE_LOG(LogAcLegacyView, Display, TEXT("emulation entry still waiting after %.2f s: %s"),
			EntryProgress.WaitSeconds, *EntryProgress.WaitReason);
		return;
	}
	if (!bEmulationActive || !Emulation || EntryProgress.bSettledReported)
	{
		return;
	}
	if (EntryProgress.ShownFrame == 0)
	{
		EntryProgress.ShownFrame = GFrameCounter;
		EntryProgress.ShownSeconds = Now;
		EntryProgress.ShownCoverage = Emulation->DescribeStaticCoverage();
		return;
	}
	if (GFrameCounter == EntryProgress.ShownFrame)
	{
		return;
	}
	if (!EntryProgress.bShownReported)
	{
		// The frame after Show is the one whose time a game-thread hitch at the entry lands in. The coverage says
		// whether the first image had its room and entities, or was mostly the clear colour while content streamed.
		EntryProgress.bShownReported = true;
		UE_LOG(LogAcLegacyView, Display,
			TEXT("emulation entry shown %.0f ms after the request; the next frame came %.0f ms later; shown with %s"),
			(EntryProgress.ShownSeconds - EntryProgress.StartSeconds) * 1000.0,
			(Now - EntryProgress.ShownSeconds) * 1000.0, *EntryProgress.ShownCoverage);
		EntryProgress.ShownCoverage.Reset();
		return;
	}
	if (Now - EntryProgress.ShownSeconds >= EntrySettleReportSeconds)
	{
		EntryProgress.bSettledReported = true;
		UE_LOG(LogAcLegacyView, Display, TEXT("emulation entry %.1f s after Show: ready=%d %s %s"),
			Now - EntryProgress.ShownSeconds, bSceneReady ? 1 : 0, bSceneReady ? TEXT("") : Emulation->GetLastFailure(),
			*Emulation->DescribeStaticCoverage());
	}
}

void UAcLegacyViewDomain::BeginEmulationEntry(double Now)
{
	bEmulationEntryPending = true;
	EmulationEntryRequestFrame = GFrameCounter;
	EntryPoseWaitStartSeconds = 0.0;
	EntryContentHoldDeadline = Now + AcOriginalView::MaxEntryContentHoldSeconds;
	EntryContentGap = TEXT("");
}

void UAcLegacyViewDomain::PrewarmEmulation(const FAcFrameContextV2& Ctx, bool bEmulationSource)
{
	if (!bEmulationSource || bEmulationActive || bEmulationEntryPending)
	{
		return;
	}
	if (!Ctx.bInWorld)
	{
		// Out of world (logged off, or the backend went away): the next world gets a fresh scene and files.
		Emulation.Reset();
		return;
	}
	// #7157: the first entry would otherwise wait while the indoor DATs open. This opens them on a worker and builds
	// no frame.
	if (!Emulation)
	{
		Emulation = MakeShared<AcOriginalView::FScene>(*Subsystem);
	}
	Emulation->Prewarm();
}

bool UAcLegacyViewDomain::HoldEntryForContent(double Now)
{
	const TCHAR* Gap = AcOriginalView::FindEntryContentGap(Emulation->GetEntryCoverage());
	if (AcOriginalView::ShouldHoldEntryForContent(Gap, Now, EntryContentHoldDeadline))
	{
		EntryContentGap = Gap;
		return true;
	}
	if (Gap && *EntryContentGap)
	{
		// Held to the cap: show what there is rather than keep the player waiting on content that may not come.
		UE_LOG(LogAcLegacyView, Display, TEXT("emulation entry content hold reached its cap with %s still streaming"),
			Gap);
	}
	EntryContentGap = TEXT("");
	return false;
}

void UAcLegacyViewDomain::FinishCameraHandoff(const FAcFrameContextV2& Ctx, bool bEmulationShownAtStart)
{
	const bool bPoseApplied = bEntryCameraPoseApplied;
	bEntryCameraPoseApplied = false;
	UAcCameraDomain* Camera = Subsystem ? Subsystem->GetDomain<UAcCameraDomain>() : nullptr;
	if (!Camera || bEmulationActive)
	{
		return;
	}
	if (bPoseApplied)
	{
		// The entry did not show this frame: the Remastered view stays on screen.
		Camera->RestorePresentedPose();
	}
	else if (bEmulationShownAtStart)
	{
		// Original View closed after the camera posed this frame for it: the Remastered view is uncovered now.
		Camera->RefreshForPresentation(Ctx);
	}
}
