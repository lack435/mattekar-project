#include "AcTeleportGate.h"

#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"

bool UAcTeleportGate::ShouldSuspendCoveredWorld(bool bEligible, double NowSeconds)
{
	// Service destination rendering at four Hz during a real load, so lighting
	// and distance-field work do not all wait for the first exposed world frame.
	// The animated portal capture still renders every frame.
	const bool bRenderWorld = bHolding && NowSeconds - LastCoveredWorldRenderSeconds >= 0.25;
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

#if WITH_DEV_AUTOMATION_TESTS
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
