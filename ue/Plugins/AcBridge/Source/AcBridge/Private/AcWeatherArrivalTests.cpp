#include "AcWeatherDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcHudLayoutTestViewport.h"
#include "AcTeleportGate.h"
#include "Misc/AutomationTest.h"

// The volcanic study's light differs most from the rest of the world's, so it stands for any arrival (#9791).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWeatherArrivalTest,
	"Mattekar.Weather.ArrivalSettlesBehindPortal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWeatherArrivalTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture;
	UAcBridgeSubsystem* Bridge = NewObject<UAcBridgeSubsystem>(Fixture.World);
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>(Bridge);
	Bridge->PortalGate = Gate;
	const FAcWeatherProfile Profile;
	// One frame of light a tenth of a second long, from the ordinary world's to the volcanic study's.
	const auto SunAfterOneFrame = [&Profile, Bridge]()
	{
		UAcWeatherDomain* Weather = NewObject<UAcWeatherDomain>(Bridge);
		Weather->Subsystem = Bridge;
		Weather->UpdateTransitionSeconds(false);
		Weather->UpdateLightingOverlay(Profile, true, true, 0.1f);
		return Weather->EasedLightingOverlay.SunIntensityMultiplier;
	};
	constexpr float Settled = 1.6f;
	TestTrue(TEXT("in the world the light eases"), SunAfterOneFrame() < 1.1f);
	Gate->bHolding = true;
	TestEqual(TEXT("behind portal space it is the destination's at once"), SunAfterOneFrame(), Settled);
	Gate->bWorldExitHold = true;
	TestTrue(TEXT("a log-off, which still shows the world, eases"), SunAfterOneFrame() < 1.1f);
	Gate->bWorldExitHold = false;
	Gate->bInboundExitPlaying = true;
	TestTrue(TEXT("and so does the world once portal space opens onto it"), SunAfterOneFrame() < 1.1f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
