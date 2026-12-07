#include "AcLavaRunComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcStaticParticles.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Util/AcFrameMath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLavaRunTest,
	"Mattekar.Particles.LavaRun",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLavaRunTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };

	// A fire program standing at landblock-local (X, Y) m of 1554.
	auto Fire = [World](uint32 Setup, uint32 Cell, double X, double Y)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UAcStaticParticleComponent* Program = NewObject<UAcStaticParticleComponent>(Actor);
		Actor->SetRootComponent(Program);
		Program->RegisterComponent();
		Program->SetupId = Setup;
		Program->ParentCellId = Cell;
		Program->SetWorldLocation(AcUtil::AcWorldToUe(
			FVector(0x15 * AcUtil::AcLandblockMeters + X, 0x54 * AcUtil::AcLandblockMeters + Y, 115.), World));
		return Program;
	};
	TestTrue(TEXT("A fire down the gully is the run's"), UAcLavaRunComponent::IsRunFire(*Fire(0x02000485, 0x15540003, 7.19, 79.18)));
	TestTrue(TEXT("So is the one by the vent"), UAcLavaRunComponent::IsRunFire(*Fire(0x02000485, 0x15540003, 9.98, 82.05)));
	TestFalse(TEXT("A fire on the crater's geyser is not"), UAcLavaRunComponent::IsRunFire(*Fire(0x02000485, 0x15540012, 60.98, 12.04)));
	TestFalse(TEXT("Nor another setup on the run"), UAcLavaRunComponent::IsRunFire(*Fire(0x020003CB, 0x15540003, 8., 80.)));
	TestFalse(TEXT("Nor a fire in a cell"), UAcLavaRunComponent::IsRunFire(*Fire(0x02000485, 0x15540100, 8., 80.)));
	return !HasAnyErrors();
}
#endif
