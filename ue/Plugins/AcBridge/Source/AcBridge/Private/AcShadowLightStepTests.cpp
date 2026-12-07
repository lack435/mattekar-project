#include "AcLightingControllerRigShared.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #4568: a shadow-casting sun or moon re-renders its whole virtual shadow map whenever it turns, so it
// follows the sky in steps rather than every frame.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShadowLightStepTest,
	"Mattekar.Lighting.ShadowLightStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShadowLightStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcLightingRig::ShouldTurnShadowLight;
	const FVector Moon = FRotator(-47.0, 36.0, 0.0).Vector();
	// One frame of moon drift, then a few seconds of it.
	const FVector NextFrame = FRotator(-47.002, 36.0, 0.0).Vector();
	const FVector SecondsLater = FRotator(-47.06, 36.0, 0.0).Vector();
	TestFalse(TEXT("a frame's drift keeps the cached shadow"), ShouldTurnShadowLight(Moon, NextFrame, 0.05f));
	TestTrue(TEXT("a step's drift turns the light"), ShouldTurnShadowLight(Moon, SecondsLater, 0.05f));
	TestTrue(TEXT("a jump (teleport, pinned phase, moonrise) turns at once"),
		ShouldTurnShadowLight(Moon, FRotator(-12.0, 45.0, 0.0).Vector(), 0.05f));
	TestTrue(TEXT("a zero step follows every change"), ShouldTurnShadowLight(Moon, NextFrame, 0.0f));
	TestFalse(TEXT("an unchanged direction never turns"), ShouldTurnShadowLight(Moon, Moon, 0.0f));
	return true;
}

#endif
