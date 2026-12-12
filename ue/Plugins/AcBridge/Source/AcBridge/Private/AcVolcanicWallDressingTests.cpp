#include "AcBiomeDressingArtifact.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVolcanicWallTiltTest,
	"Mattekar.Biome.VolcanicWallTilt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVolcanicWallTiltTest::RunTest(const FString&)
{
	using AcBiomePlacementContract::SurfaceTiltValid;
	const FString Wall(TEXT("species/volcanic-wall-shelf"));
	const FString Ground(TEXT("species/grass-blade"));
	TestTrue(TEXT("Steep fitted caldera wall accepted"), SurfaceTiltValid(Wall, 1000, 6800));
	TestTrue(TEXT("Wall limit is inclusive on both axes"), SurfaceTiltValid(Wall, -7282, 7282));
	TestFalse(TEXT("Overhanging wall rejected"), SurfaceTiltValid(Wall, 7283, 0));
	TestFalse(TEXT("Excessive negative roll rejected"), SurfaceTiltValid(Wall, 0, -7283));
	TestTrue(TEXT("Ground retains its inclusive limit"), SurfaceTiltValid(Ground, -4096, 4096));
	TestFalse(TEXT("Wall admission does not widen ground tilt"), SurfaceTiltValid(Ground, 0, 6800));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
