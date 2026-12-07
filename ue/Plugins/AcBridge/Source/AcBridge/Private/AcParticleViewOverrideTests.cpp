#include "AcEffectsDomain.h"
#include "Components/SceneComponent.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcParticleViewOverrideTest,
	"Mattekar.Particles.ViewOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcParticleViewOverrideTest::RunTest(const FString& Parameters)
{
	UAcEffectsDomain* Effects = NewObject<UAcEffectsDomain>();
	USceneComponent* Capture = NewObject<USceneComponent>();
	Capture->SetWorldLocation(FVector(120.0, -340.0, 560.0));
	FVector Viewer{FVector::ZeroVector};
	TestFalse(TEXT("no camera sampled yet"), Effects->GetParticleViewCamera(Viewer));

	Effects->SetParticleViewOverride(Capture);
	TestTrue(TEXT("a capture camera is the viewer while it is set"), Effects->GetParticleViewCamera(Viewer));
	TestEqual(TEXT("at the capture camera"), Viewer, FVector(120.0, -340.0, 560.0));
	Capture->SetWorldLocation(FVector(0.0, 0.0, 90.0));
	Effects->GetParticleViewCamera(Viewer);
	TestEqual(TEXT("and it follows the camera"), Viewer, FVector(0.0, 0.0, 90.0));

	Effects->SetParticleViewOverride(nullptr);
	TestFalse(TEXT("cleared, the player's camera is back (none here)"), Effects->GetParticleViewCamera(Viewer));
	return true;
}
#endif
