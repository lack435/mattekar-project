#include "AcTeleportGate.h"

#include "AcUpscalerPolicy.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"

// Service destination rendering at four Hz during a real load, so lighting and distance-field
// work do not all wait for the first exposed world frame.
static constexpr double CoveredWorldRenderInterval = 0.25;
// While background PSO compiles run, a covered render would make the render thread wait on the
// pipelines it first needs, stalling the tunnel frame with it (#8607). Defer it, but never past
// this, so a destination that keeps requesting new pipelines still gets its renderer work done.
static constexpr double CoveredWorldRenderMaxDeferral = 1.0;

bool UAcTeleportGate::ShouldSuspendCoveredWorld(bool bEligible, double NowSeconds, uint32 PendingPsoPrecaches)
{
	// The animated portal capture still renders every frame.
	const double SinceRender = NowSeconds - LastCoveredWorldRenderSeconds;
	const bool bDue = SinceRender >= CoveredWorldRenderInterval;
	const bool bDeferForPsos = PendingPsoPrecaches > 0 && SinceRender < CoveredWorldRenderMaxDeferral;
	const bool bRenderWorld = bHolding && bDue && !bDeferForPsos;
	if (!bEligible || bRenderWorld)
	{
		LastCoveredWorldRenderSeconds = NowSeconds;
		return false;
	}
	return true;
}

void UAcTeleportGate::SetCoveredWorldRenderingSuspended(bool bSuspend)
{
	CoveredWorldRendering.SetViewport(bSuspend ? PortalViewport.Get() : nullptr);
}

void UAcTeleportGate::SetFrameGenerationSuspended(bool bSuspend)
{
	if (bFrameGenerationSuspended != bSuspend)
	{
		bFrameGenerationSuspended = bSuspend;
		AcUpscalerPolicy::SetFrameGenerationSuspended(AcUpscalerPolicy::EFrameGenerationHolder::PortalSpace, bSuspend);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "AcDistanceFieldRebuild.h"
#include "Containers/Ticker.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalWorldRenderingTest,
	"Mattekar.Streaming.Portal.CoveredWorldRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalWorldRenderingTest::RunTest(const FString&)
{
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	TestTrue(TEXT("idle preview can skip the covered world"), Gate->ShouldSuspendCoveredWorld(true, 10.0));
	Gate->bHolding = true;
	TestFalse(TEXT("a real load services renderer work"), Gate->ShouldSuspendCoveredWorld(true, 10.0));
	TestTrue(TEXT("intermediate frames retain the reduced GPU cost"), Gate->ShouldSuspendCoveredWorld(true, 10.20));
	TestFalse(TEXT("a long hold services renderer work at the cadence boundary"), Gate->ShouldSuspendCoveredWorld(true, 10.25));
	TestFalse(TEXT("reveal renders regardless of cadence"), Gate->ShouldSuspendCoveredWorld(false, 10.27));
	TestTrue(TEXT("a recently rendered view can be covered again"), Gate->ShouldSuspendCoveredWorld(true, 10.30));
	Gate->bHolding = false;
	TestTrue(TEXT("returning to idle preview stops periodic world rendering"), Gate->ShouldSuspendCoveredWorld(true, 20.0));
	Gate->bHolding = true;
	TestFalse(TEXT("a due render with no pipelines compiling proceeds"), Gate->ShouldSuspendCoveredWorld(true, 30.0, 0));
	TestTrue(TEXT("a due render waits while pipelines compile"), Gate->ShouldSuspendCoveredWorld(true, 30.5, 12));
	TestFalse(TEXT("it renders once they drain"), Gate->ShouldSuspendCoveredWorld(true, 30.6, 0));
	TestTrue(TEXT("compiles keep deferring the next render"), Gate->ShouldSuspendCoveredWorld(true, 31.5, 3));
	TestFalse(TEXT("but never past the deferral bound"), Gate->ShouldSuspendCoveredWorld(true, 31.7, 3));
	TestFalse(TEXT("reveal renders whatever is compiling"), Gate->ShouldSuspendCoveredWorld(false, 31.8, 3));
	Gate->bHolding = false;
	const int32 Rebuilds = AcDistanceFieldRebuild::GetRebuildCount();
	Gate->bWorldWasHidden = true;
	Gate->RebuildDistanceFieldOnceVisible();
	Gate->RebuildDistanceFieldOnceVisible();
	FTSTicker::GetCoreTicker().Tick(1.0f);
	TestEqual(TEXT("showing the world rebuilds Lumen's field once"), AcDistanceFieldRebuild::GetRebuildCount(), Rebuilds + 1);
	UGameViewportClient* Viewport = NewObject<UGameViewportClient>(GEngine);
	Gate->PortalViewport = Viewport;
	Gate->SetCoveredWorldRenderingSuspended(true);
	TestTrue(TEXT("opaque portal suspends the covered player view"), Viewport->bDisableWorldRendering);
	Gate->SetCoveredWorldRenderingSuspended(true);
	Gate->SetCoveredWorldRenderingSuspended(false);
	TestFalse(TEXT("repeated hold updates preserve restoration ownership"), Viewport->bDisableWorldRendering);
	Viewport->bDisableWorldRendering = true;
	Gate->SetCoveredWorldRenderingSuspended(true);
	Gate->SetCoveredWorldRenderingSuspended(false);
	TestTrue(TEXT("an already disabled viewport is not enabled by the gate"), Viewport->bDisableWorldRendering);
	Viewport->bDisableWorldRendering = false;
	Gate->SetCoveredWorldRenderingSuspended(true);
	UGameViewportClient* Replacement = NewObject<UGameViewportClient>(GEngine);
	Gate->PortalViewport = Replacement;
	Gate->SetCoveredWorldRenderingSuspended(true);
	TestFalse(TEXT("changing viewport releases the previous view"), Viewport->bDisableWorldRendering);
	TestTrue(TEXT("the replacement viewport is suspended"), Replacement->bDisableWorldRendering);
	Gate->OnBridgeLost();
	TestFalse(TEXT("bridge loss restores rendering before removing cover"), Replacement->bDisableWorldRendering);
	Gate->PortalViewport = Viewport;
	Gate->SetCoveredWorldRenderingSuspended(true);
	Gate->Deinitialize();
	TestFalse(TEXT("shutdown restores rendering"), Viewport->bDisableWorldRendering);
	return true;
}
#endif
