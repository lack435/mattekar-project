// Automation tests for the teleport-gate portal visual-math (AcTeleportGatePortalVisualMath.h) and the
// camera arrival-impulse queue it feeds. Pure code motion split out of AcTeleportGatePortalVisual.cpp
// -- the assertions are unchanged; the math helpers now live in the AcTeleportGatePortalPrivate namespace.

#include "AcCameraDomain.h"
#include "AcTeleportGatePortalVisualMath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcBridgeReaderTypes.h"
#include "AcFrameContext.h"
#include "AcHudLayoutTestViewport.h"
#include "AcPortalRig.h"
#include "AcTeleportGate.h"
#include "AcUiZBands.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Images/SImage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalRenditionSwitchTest,
	"Mattekar.Streaming.Portal.RenditionSwitch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalRenditionSwitchTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	Gate->Assets = NewObject<UAcAssetLibrary>();
	Gate->PortalRig = Viewport.World->SpawnActor<AAcPortalRig>();
	if (!TestTrue(TEXT("mounted fixture rig"), Gate->PortalRig.IsValid()))
	{
		return false;
	}
	const TSharedRef<SImage> Image = SNew(SImage);
	Gate->PortalWidget = Image;
	Gate->PortalViewport = Viewport.World->GetGameViewport();
	if (!TestTrue(TEXT("owned fixture viewport"), Gate->PortalViewport.IsValid()))
	{
		return false;
	}
	Gate->PortalViewport->AddViewportWidgetContent(Image, AcUiZBands::TeleportPortal);
	TestEqual(TEXT("the fixture image is attached"), Viewport.Layer->GetChildren()->Num(), 1);
	Gate->bPortalTunnelAuthored = true;
	TestFalse(TEXT("the purity audit rejects an authored portal capture"), Gate->OwnsRetailPortalSurface(*Image));
	Gate->bPortalTunnelAuthored = false;
	TestTrue(TEXT("the purity audit accepts the gate's Classic capture"), Gate->OwnsRetailPortalSurface(*Image));
	const TSharedRef<SImage> Unrelated = SNew(SImage);
	TestFalse(TEXT("an unrelated image remains visible to the audit"), Gate->OwnsRetailPortalSurface(*Unrelated));
	Gate->SetCoveredWorldRenderingSuspended(true);
	Gate->bHolding = true;
	Gate->bPortalActive = true;
	Gate->bSawActive = true;
	Gate->HoldStartSeconds = FPlatformTime::Seconds();
	Gate->PortalFirstVisibleSeconds = Gate->HoldStartSeconds;
	const uint8 SelectedRendition = Gate->Assets->GetPortalEffectsRendition();
	Gate->MountedPortalRendition = SelectedRendition;

	const TWeakObjectPtr<AAcPortalRig> MountedRig = Gate->PortalRig;
	TestTrue(TEXT("unchanged rendition reuses its capture"), Gate->EnsurePortalSpawned(Viewport.World));
	TestTrue(TEXT("unchanged rendition retains the mounted actor"), Gate->PortalRig == MountedRig);

	// Model a switch after the fixed exit starts. The fixture has no replacement assets.
	const uint8 PreviousRendition = SelectedRendition == 0 ? 2 : 0;
	Gate->MountedPortalRendition = PreviousRendition;
	Gate->bInboundExitPlaying = true;
	Gate->AdvancePortalVisual(Viewport.World);
	TestFalse(TEXT("the previous capture is destroyed"), MountedRig.IsValid());
	TestTrue(TEXT("the black fallback replaces the previous image"), Gate->PortalWidget.IsValid()
		&& Gate->PortalWidget.Get() != &Image.Get());
	TestTrue(TEXT("the gate's black fallback also belongs to the transition"),
		Gate->PortalWidget && Gate->OwnsRetailPortalSurface(*Gate->PortalWidget));
	TestEqual(TEXT("the fallback is the sole overlay"), Viewport.Layer->GetChildren()->Num(), 1);
	TestFalse(TEXT("the fallback allows the destination to render"), Viewport.World->GetGameViewport()->bDisableWorldRendering);
	TestTrue(TEXT("the same transition still owns the hold"), Gate->IsHolding());
	TestEqual(TEXT("the hold clock survives the visual switch"), Gate->HoldStartSeconds, Gate->PortalFirstVisibleSeconds);
	TestFalse(TEXT("the fallback cannot wait for an absent collapse"), Gate->bInboundExitPlaying);
	TestTrue(TEXT("the hold can retry its replacement"), Gate->bPortalReplacementPending);

	Gate->TickHoldRelease(Viewport.World, FAcTeleportState{}, false);
	TestFalse(TEXT("the normal release still ends the hold"), Gate->IsHolding());
	TestFalse(TEXT("the released transition stops trying to mount an image"), Gate->bPortalReplacementPending);
	TestEqual(TEXT("the black fallback is removed on release"), Viewport.Layer->GetChildren()->Num(), 0);

	Gate->PortalRig = Viewport.World->SpawnActor<AAcPortalRig>();
	if (!TestTrue(TEXT("previous hold has a capture"), Gate->PortalRig.IsValid()))
	{
		return false;
	}
	Gate->MountedPortalRendition = PreviousRendition;
	Gate->bHolding = true;
	Gate->bPortalActive = true;
	Gate->PortalFirstVisibleSeconds = FPlatformTime::Seconds();
	FAcTeleportState NextTeleport{};
	NextTeleport.bActive = true;
	NextTeleport.DestLandblock = 0xBB9F;
	NextTeleport.DestCellId = 0xBB9F0040;
	const FAcFrameContextV2 Context{};
	Gate->BeginTransitionHold(Viewport.World, Context, NextTeleport, false, true, false, false, false);
	TestFalse(TEXT("the chained hold discards the old capture"), Gate->PortalRig.IsValid());
	TestTrue(TEXT("the chained hold can retry its cold capture"), Gate->bPortalReplacementPending);
	TestEqual(TEXT("the chained hold starts its own visual clock"), Gate->PortalFirstVisibleSeconds, 0.0);
	Gate->BeginTransitionHold(Viewport.World, Context, NextTeleport, false, true, false, false, false);
	TestTrue(TEXT("another re-arm keeps a pending capture eligible"), Gate->bPortalReplacementPending);
	Gate->TickHoldRelease(Viewport.World, FAcTeleportState{}, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalCaptureSizeTest,
	"Mattekar.Streaming.Portal.CaptureSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalCaptureSizeTest::RunTest(const FString&)
{
	using AcTeleportGatePortalPrivate::PortalCaptureSize;
	TestEqual(TEXT("portal respects the world's 58 percent render scale"),
		PortalCaptureSize(FIntPoint(3440, 1440), 58.0f, 3), FIntPoint(1995, 835));
	const FIntPoint Capped = PortalCaptureSize(FIntPoint(3440, 1440), 100.0f, 1);
	TestTrue(TEXT("Effects medium bounds ultrawide pixel work"), Capped.X * Capped.Y <= 1280 * 720);
	TestTrue(TEXT("ultrawide aspect survives within one pixel of rounding"),
		FMath::Abs(double(Capped.X) / Capped.Y - 3440.0 / 1440.0) < 0.005);
	TestEqual(TEXT("small windows are never upscaled"),
		PortalCaptureSize(FIntPoint(640, 480), 150.0f, 4), FIntPoint(640, 480));
	TestEqual(TEXT("zero-sized startup gets a usable fallback"),
		PortalCaptureSize(FIntPoint::ZeroValue, 0.0f, 3), FIntPoint(1280, 720));
	TestEqual(TEXT("automatic percentage still uses the quality cap"),
		PortalCaptureSize(FIntPoint(3840, 2160), 0.0f, 0), FIntPoint(960, 540));
	TestEqual(TEXT("quality outside the supported range clamps safely"),
		PortalCaptureSize(FIntPoint(3840, 2160), 100.0f, -1), FIntPoint(960, 540));
	const FIntPoint Portrait = PortalCaptureSize(FIntPoint(1440, 3440), 58.0f, 3);
	TestEqual(TEXT("portrait resize uses the same scale on both axes"), Portrait, FIntPoint(835, 1995));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalCollapseAccentTest,
	"Mattekar.Streaming.Portal.CollapseAccent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalCollapseAccentTest::RunTest(const FString&)
{
	using namespace AcTeleportGatePortalPrivate;
	const FPortalCollapseResponse Held = EvaluatePortalCollapseResponse(true, false, 1.0f, 0.0f);
	TestEqual(TEXT("ordinary travel has no accent"), Held.Accent, 0.0f);
	TestEqual(TEXT("ordinary travel keeps full brightness"), Held.Settle, 0.0f);
	TestEqual(TEXT("ordinary travel keeps the closed-loop bend"), Held.Straighten, 0.0f);
	TestEqual(TEXT("straightening follows the bounded tunnel squeeze"),
		EvaluatePortalCollapseResponse(true, false, 1.0f, 0.5f).Straighten, 0.125f);
	TestEqual(TEXT("straightening is limited at peak pressure"),
		EvaluatePortalCollapseResponse(true, false, 1.0f, 1.0f).Straighten, 0.25f);
	TestEqual(TEXT("collapse carries the accent"),
		EvaluatePortalCollapseResponse(true, false, 1.0f, 0.7f).Accent, 1.0f);
	const FPortalCollapseResponse Late = EvaluatePortalCollapseResponse(true, false, 1.0f, 0.9f);
	TestEqual(TEXT("late collapse does not return to cyan"), Late.Accent, 1.0f);
	TestTrue(TEXT("brightness settles continuously"), Late.Settle > 0.0f && Late.Settle < 1.0f);
	TestEqual(TEXT("settling completes at the hard cut"),
		EvaluatePortalCollapseResponse(true, false, 1.0f, 1.0f).Settle, 1.0f);
	const FPortalCollapseResponse Reveal = EvaluatePortalCollapseResponse(true, false, 0.0f, 0.9f);
	TestEqual(TEXT("world reveal does not replay the accent"),
		Reveal.Accent, 0.0f);
	TestEqual(TEXT("world reveal does not inherit settling"), Reveal.Settle, 0.0f);
	TestEqual(TEXT("world reveal does not inherit straightening"), Reveal.Straighten, 0.0f);
	const FPortalCollapseResponse Classic = EvaluatePortalCollapseResponse(false, false, 1.0f, 0.9f);
	TestEqual(TEXT("Classic stays unchanged"),
		Classic.Accent, 0.0f);
	TestEqual(TEXT("Classic particles do not dim"), Classic.Settle, 0.0f);
	TestEqual(TEXT("Classic keeps its geometry"), Classic.Straighten, 0.0f);
	const FPortalCollapseResponse Logout = EvaluatePortalCollapseResponse(true, true, 1.0f, 0.9f);
	TestEqual(TEXT("logout does not play an arrival accent backwards"),
		Logout.Accent, 0.0f);
	TestEqual(TEXT("logout particles do not dim"), Logout.Settle, 0.0f);
	TestEqual(TEXT("logout keeps its bend"), Logout.Straighten, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalTunnelHoldPhaseTest,
	"Mattekar.Streaming.Portal.TunnelHoldPhase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalTunnelHoldPhaseTest::RunTest(const FString&)
{
	using namespace AcTeleportGatePortalPrivate;
	const FInboundExitVisual Held = EvaluateInboundExitVisual(false, 60.0, false);
	TestEqual(TEXT("load hold keeps the moving tunnel opaque"), Held.Alpha, 1.0f);
	TestEqual(TEXT("load hold never freezes an extreme warp"), Held.Warp, 0.0f);
	TestFalse(TEXT("load hold is not a cosmetic-exit completion"), Held.bComplete);

	const FInboundExitVisual CollapseMid = EvaluateInboundExitVisual(
		true, kInboundCollapseSeconds * 0.5, false);
	TestEqual(TEXT("collapse remains on portal source"), CollapseMid.Alpha, 1.0f);
	TestTrue(TEXT("collapse midpoint follows the fixed smoothstep"),
		FMath::IsNearlyEqual(CollapseMid.Warp, 0.5f, KINDA_SMALL_NUMBER));

	const FInboundExitVisual Cut = EvaluateInboundExitVisual(true, kInboundCollapseSeconds, false);
	TestEqual(TEXT("cut switches to the world source"), Cut.Alpha, 0.0f);
	TestEqual(TEXT("cut occurs at peak warp"), Cut.Warp, 1.0f);

	const FInboundExitVisual Done = EvaluateInboundExitVisual(true, kInboundExitSeconds, false);
	TestEqual(TEXT("completed reveal is normal world"), Done.Alpha, 0.0f);
	TestEqual(TEXT("completed reveal has no warp"), Done.Warp, 0.0f);
	TestTrue(TEXT("fixed cosmetic exit completes at 1.983 seconds"), Done.bComplete);

	const FVector AuthoredForward = PortalTunnelBaseRotation(true, 0.0f, 0.0f, 0.0f)
		.Quaternion().RotateVector(-FVector::RightVector);
	TestTrue(TEXT("authored Interchange -Y tunnel axis faces the +X capture"),
		AuthoredForward.Equals(FVector::ForwardVector, KINDA_SMALL_NUMBER));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalEjectionTest,
	"Mattekar.Streaming.Portal.RemasteredEjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalEjectionTest::RunTest(const FString&)
{
	using namespace AcTeleportGatePortalPrivate;
	const FInboundExitVisual Held = EvaluateInboundExitVisual(false, 60.0, true);
	TestEqual(TEXT("load time remains in the ordinary tunnel"), Held.Warp, 0.0f);
	TestEqual(TEXT("hold never exposes the destination"), Held.Alpha, 1.0f);
	TestEqual(TEXT("hold resets a cancelled rupture"), Held.Rupture, 0.0f);
	TestTrue(TEXT("hold resets all recoil"), Held.Motion.Equals(FLinearColor(0, 0, 0, 0)));
	TestFalse(TEXT("long hold cannot finish the ejection"), Held.bComplete);
	const FInboundExitVisual Start = EvaluateInboundExitVisual(true, 0.0, true);
	TestEqual(TEXT("ejection starts without a motion jump"), Start.Warp, 0.0f);
	const FInboundExitVisual Pressure = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.42, true);
	TestTrue(TEXT("collapse is well under way before release, like retail's one-second arc"),
		Pressure.Warp > 0.5f && Pressure.Warp < 1.0f);
	TestEqual(TEXT("collapse still covers the destination"), Pressure.Rupture, 0.0f);
	const FInboundExitVisual Quarter = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.20, true);
	TestTrue(TEXT("collapse builds continuously from the start rather than snapping late"),
		Quarter.Warp > 0.1f && Quarter.Warp < Pressure.Warp);
	const FInboundExitVisual BeforeCut = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.55, true);
	TestEqual(TEXT("cover holds until the peak"), BeforeCut.Rupture, 0.0f);
	const FInboundExitVisual Impact = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.56, true);
	TestTrue(TEXT("hard cut to the world exactly at peak collapse, no drawn tear"),
		Impact.Rupture == 1.0f && FMath::IsNearlyEqual(Impact.Warp, 1.0f));
	TestTrue(TEXT("landing exposure is already armed under cover before the cut"),
		BeforeCut.Landing.A > 0.9f && BeforeCut.Landing.B > 0.9f && BeforeCut.Rupture == 0.0f);
	const FInboundExitVisual Recoil = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.76, true);
	TestEqual(TEXT("portal is gone before destination recoil ends"), Recoil.Rupture, 1.0f);
	TestTrue(TEXT("world carries the release, not a bare cut"), Recoil.Warp > 0.0f && Recoil.Motion.B > 0.0f);
	TestTrue(TEXT("landing has not started while the cover is still up"),
		Pressure.Landing.Equals(FLinearColor(0, 0, 0, 0)));
	const FInboundExitVisual Landing = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.62, true);
	TestTrue(TEXT("world lands with glare, forward punch and roll just after the cut"),
		Landing.Landing.A > 0.2f && Landing.Landing.B > 0.05f && FMath::Abs(Landing.Landing.G) > 0.05f);
	TestTrue(TEXT("landing envelope stays normalized"),
		FMath::Abs(Landing.Landing.R) <= 1.0f && FMath::Abs(Landing.Landing.G) <= 1.0f
		&& Landing.Landing.B <= 1.0f && Landing.Landing.A <= 1.0f);
	TestTrue(TEXT("hold has no landing"), Held.Landing.Equals(FLinearColor(0, 0, 0, 0)));
	const FInboundExitVisual Settled = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.97, true);
	TestEqual(TEXT("warp settles before control release"), Settled.Warp, 0.0f);
	TestTrue(TEXT("recoil settles before control release"), Settled.Motion.Equals(FLinearColor(0, 0, 0, 0)));
	TestTrue(TEXT("landing settles before control release"), Settled.Landing.Equals(FLinearColor(0, 0, 0, 0)));
	TestFalse(TEXT("source reveal alone does not release control"), Settled.bComplete);
	const FInboundExitVisual Cut = EvaluateInboundExitVisual(true, kInboundExitSeconds, true);
	TestEqual(TEXT("ejection reveals the world with no warp"), Cut.Warp, 0.0f);
	TestEqual(TEXT("completed ejection removes the overlay"), Cut.Alpha, 0.0f);
	TestTrue(TEXT("ejection preserves the existing total cosmetic duration"), Cut.bComplete);
	const FInboundExitVisual Late = EvaluateInboundExitVisual(true, kInboundExitSeconds + 3.0, true);
	TestTrue(TEXT("a late frame cannot replay the tunnel"), Late.bComplete && Late.Alpha == 0.0f && Late.Warp == 0.0f);
	TestEqual(TEXT("a late frame leaves the rupture open"), Late.Rupture, 1.0f);
	TestTrue(TEXT("a late frame cannot replay recoil"), Late.Motion.Equals(FLinearColor(0, 0, 0, 0)));
	TestTrue(TEXT("a late frame cannot replay the landing"), Late.Landing.Equals(FLinearColor(0, 0, 0, 0)));
	const FInboundExitVisual ClassicCut = EvaluateInboundExitVisual(true, kInboundExitSeconds * 0.62, false);
	TestTrue(TEXT("Classic has no landing"), ClassicCut.Landing.Equals(FLinearColor(0, 0, 0, 0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalLandingImpulseTest,
	"Mattekar.Streaming.Portal.LandingImpulse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalLandingImpulseTest::RunTest(const FString&)
{
	// The world pointers are only compared by the impulse queue, never dereferenced.
	const UWorld* WorldA = reinterpret_cast<const UWorld*>(static_cast<uintptr_t>(0x1000));
	const UWorld* WorldB = reinterpret_cast<const UWorld*>(static_cast<uintptr_t>(0x2000));
	AcCameraArrival::Clear();
	TestTrue(TEXT("empty queue yields a zero impulse"), AcCameraArrival::Consume(WorldA).IsZero());

	AcCameraArrival::SetImpulse(WorldA, 8.0f, -3.0f, 40.0f, 2.0f, 0.5f);
	TestTrue(TEXT("another world's camera cannot consume the pulse"), AcCameraArrival::Consume(WorldB).IsZero());
	const AcCameraArrival::FImpulse Taken = AcCameraArrival::Consume(WorldA);
	TestTrue(TEXT("the owning world receives the queued pulse"),
		Taken.FovDeltaDeg == 8.0f && Taken.RollDeg == -3.0f && Taken.DropCm == 40.0f
		&& Taken.ExposureEV == 2.0f && Taken.TintAmount == 0.5f);
	TestTrue(TEXT("a pulse is applied exactly once"), AcCameraArrival::Consume(WorldA).IsZero());

	AcCameraArrival::SetImpulse(WorldA, 200.0f, 90.0f, 1000.0f, 20.0f, 5.0f);
	const AcCameraArrival::FImpulse Clamped = AcCameraArrival::Consume(WorldA);
	TestTrue(TEXT("impulse amplitudes are clamped to the camera's safe range"),
		Clamped.FovDeltaDeg == 45.0f && Clamped.RollDeg == 20.0f && Clamped.DropCm == 120.0f
		&& Clamped.ExposureEV == 6.0f && Clamped.TintAmount == 1.0f);

	AcCameraArrival::SetImpulse(WorldA, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f);
	AcCameraArrival::Clear(WorldA); // portal teardown / cancelled arrival in this world
	TestTrue(TEXT("teardown drops a queued pulse before any camera can apply it"),
		AcCameraArrival::Consume(WorldA).IsZero());

	// Two PIE worlds queue in the same frame: neither overwrites nor clears the other.
	AcCameraArrival::SetImpulse(WorldA, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f);
	AcCameraArrival::SetImpulse(WorldB, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f);
	AcCameraArrival::Clear(WorldA);
	TestTrue(TEXT("clearing one world leaves the other world's pulse queued"),
		AcCameraArrival::Consume(WorldA).IsZero() && AcCameraArrival::Consume(WorldB).ExposureEV == 3.0f);
	AcCameraArrival::SetImpulse(WorldA, 8.0f, 0.0f, 0.0f, 0.0f, 0.0f);
	AcCameraArrival::SetImpulse(WorldB, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f);
	TestTrue(TEXT("simultaneous worlds each receive their own pulse"),
		AcCameraArrival::Consume(WorldB).ExposureEV == 3.0f && AcCameraArrival::Consume(WorldA).FovDeltaDeg == 8.0f);
	AcCameraArrival::Clear();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalEntryTest,
	"Mattekar.Streaming.Portal.RemasteredEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalEntryTest::RunTest(const FString&)
{
	using namespace AcTeleportGatePortalPrivate;
	const FPortalEntryVisual Start = EvaluatePortalEntryVisual(true, 0.0, 1.0f);
	TestTrue(TEXT("entry starts under tension, without a slow wind-up"), Start.Warp > 0.3f);
	const FPortalEntryVisual Peak = EvaluatePortalEntryVisual(true, 0.055, 1.0f);
	TestTrue(TEXT("entry peaks quickly without reaching the singularity"),
		FMath::IsNearlyEqual(Peak.Warp, 0.9f));
	const FPortalEntryVisual Half = EvaluatePortalEntryVisual(true, 0.055, 0.5f);
	TestTrue(TEXT("entry intensity scales warp and jolt together"),
		FMath::IsNearlyEqual(Half.Warp, Peak.Warp * 0.5f) && Half.Motion.Equals(Peak.Motion * 0.5f));
	TestTrue(TEXT("mid-recovery releases tension"), EvaluatePortalEntryVisual(true, 0.2, 1.0f).Warp < Peak.Warp);
	const FPortalEntryVisual Settled = EvaluatePortalEntryVisual(true, kPortalEntrySeconds, 1.0f);
	TestEqual(TEXT("entry ends at 400 ms"), Settled.Warp, 0.0f);
	TestTrue(TEXT("entry leaves no jolt or stretch"), Settled.Motion.Equals(FLinearColor(0, 0, 0, 0)));
	const FPortalEntryVisual LongHold = EvaluatePortalEntryVisual(true, 60.0, 1.0f);
	TestTrue(TEXT("loading and late frames cannot replay entry"),
		LongHold.Warp == 0.0f && LongHold.Motion.Equals(FLinearColor(0, 0, 0, 0)));
	const FPortalEntryVisual Disabled = EvaluatePortalEntryVisual(false, 0.055, 1.0f);
	TestTrue(TEXT("Classic, logout, reveal and debug warp can bypass entry"),
		Disabled.Warp == 0.0f && Disabled.Motion.Equals(FLinearColor(0, 0, 0, 0)));
	const FPortalEntryVisual Zero = EvaluatePortalEntryVisual(true, 0.055, 0.0f);
	TestTrue(TEXT("zero strength is ordinary travel"),
		Zero.Warp == 0.0f && Zero.Motion.Equals(FLinearColor(0, 0, 0, 0)));
	TestEqual(TEXT("negative strength clamps to off"), EvaluatePortalEntryVisual(true, 0.055, -1.0f).Warp, 0.0f);
	TestEqual(TEXT("oversized strength cannot sample outside the source"),
		EvaluatePortalEntryVisual(true, 0.055, 2.0f).Warp, Peak.Warp);
	return true;
}

#endif
